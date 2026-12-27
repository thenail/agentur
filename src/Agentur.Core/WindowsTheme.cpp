#include "pch.h"
#include "WindowsTheme.h"

#include <array>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")

namespace Agentur::Core
{
    namespace
    {
        // ---------------------------------------------------- the accent's shades

        // In Oklab, where the same lightness looks as light in every colour.
        struct Lab { double L, A, B; };

        Lab ToLab(uint32_t rgb)
        {
            auto linear = [](uint32_t c) { double v = (c & 0xFF) / 255.0; return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
            double r = linear(rgb >> 16), g = linear(rgb >> 8), b = linear(rgb);
            double l = std::cbrt(.4122214708 * r + .5363325363 * g + .0514459929 * b);
            double m = std::cbrt(.2119034982 * r + .6806995451 * g + .1073969566 * b);
            double s = std::cbrt(.0883024619 * r + .2817188376 * g + .6299787005 * b);
            return { .2104542553 * l + .7936177850 * m - .0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + .4505937099 * s,
                     .0259040371 * l + .7827717662 * m - .8086757660 * s };
        }

        std::array<double, 3> ToLinear(Lab const& c)
        {
            double l = c.L + .3963377774 * c.A + .2158037573 * c.B, m = c.L - .1055613458 * c.A - .0638541728 * c.B, s = c.L - .0894841775 * c.A - 1.2914855480 * c.B;
            l = l * l * l;
            m = m * m * m;
            s = s * s * s;
            return { 4.0767416621 * l - 3.3077115913 * m + .2309699292 * s, -1.2684380046 * l + 2.6097574011 * m - .3413193965 * s,
                     -.0041960863 * l - .7034186147 * m + 1.7076147010 * s };
        }

        uint32_t Shade(Lab colour, double lightness)
        {
            // As much of the colour as a screen can show at that lightness.
            double least = 0, most = 1;
            auto with = [&](double part) { return ToLinear({ lightness, colour.A * part, colour.B * part }); };
            auto shown = [](auto const& c) { return std::all_of(c.begin(), c.end(), [](double v) { return v >= -1e-4 && v <= 1.0001; }); };
            if (shown(with(1))) least = 1;
            else
                for (int i = 0; i < 20; ++i) (shown(with((least + most) / 2)) ? least : most) = (least + most) / 2;
            uint32_t rgb = 0;
            for (double v : with(least))
            {
                v = std::clamp(v, 0.0, 1.0);
                v = v <= .0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - .055;
                rgb = rgb << 8 | static_cast<uint32_t>(std::lround(v * 255));
            }
            return rgb;
        }

        // ---------------------------------------------------- the file

        std::wstring Value(std::wstring const& file, wchar_t const* section, wchar_t const* key)
        {
            wchar_t text[2048]{};
            GetPrivateProfileStringW(section, key, L"", text, ARRAYSIZE(text), file.c_str());
            return text;
        }

        std::wstring Expanded(std::wstring const& text)
        {
            wchar_t whole[4096]{};
            auto length = ExpandEnvironmentStringsW(text.c_str(), whole, ARRAYSIZE(whole));
            return length && length <= ARRAYSIZE(whole) ? whole : text;
        }

        std::wstring FolderOf(std::wstring const& file) { return file.substr(0, file.find_last_of(L'\\')); }

        bool IsFile(std::wstring const& path)
        {
            auto attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
        }

        /// The picture's full path; empty if it is not there, or not on a
        /// drive: a theme from someone else is not to make this PC call another.
        std::wstring Picture(std::wstring path, std::wstring const& folder)
        {
            if (path.empty()) return {};
            for (auto const& [name, stands] : { std::pair<std::wstring, std::wstring>{ L"%ResourceDir%", L"%SystemRoot%\\Resources" }, { L"%ThemeDir%", folder + L"\\" } })
                if (_wcsnicmp(path.c_str(), name.c_str(), name.size()) == 0) path = stands + path.substr(name.size());
            path = Expanded(path);
            std::replace(path.begin(), path.end(), L'/', L'\\');
            if (path.starts_with(L"\\")) return {};
            if (path.size() < 2 || path[1] != L':') path = folder + L"\\" + path;
            wchar_t whole[MAX_PATH]{};
            auto length = GetFullPathNameW(path.c_str(), MAX_PATH, whole, nullptr);
            if (!length || length >= MAX_PATH || whole[1] != L':') return {};
            return IsFile(whole) ? whole : std::wstring();
        }

        std::wstring NameOf(std::wstring const& file)
        {
            auto name = Value(file, L"Theme", L"DisplayName");
            if (name.starts_with(L"@"))
            {
                // In a library of Windows', in the user's language.
                wchar_t text[256]{};
                name = SUCCEEDED(SHLoadIndirectString(Expanded(name).c_str(), text, ARRAYSIZE(text), nullptr)) ? text : L"";
            }
            if (!name.empty()) return name;
            name = file.substr(file.find_last_of(L'\\') + 1);
            return name.substr(0, name.find_last_of(L'.'));
        }

        void Look(std::wstring const& folder, bool inside, std::vector<WindowsTheme>& found)
        {
            WIN32_FIND_DATAW each{};
            HANDLE search = FindFirstFileW((folder + L"\\*").c_str(), &each);
            if (search == INVALID_HANDLE_VALUE) return;
            do
            {
                std::wstring name = each.cFileName;
                if (each.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    if (inside && name != L"." && name != L"..") Look(folder + L"\\" + name, false, found);
                }
                else if (name.size() > 6 && _wcsicmp(name.c_str() + name.size() - 6, L".theme") == 0)
                    if (auto theme = WindowsTheme::Read(folder + L"\\" + name)) found.push_back(*theme);
            } while (FindNextFileW(search, &each));
            FindClose(search);
        }
    }

    AccentShades AccentShades::Of(uint32_t rgb)
    {
        rgb &= 0xFFFFFF;
        auto lab = ToLab(rgb);
        // As light as Windows' own of its blue.
        return { rgb, Shade(lab, .65), Shade(lab, .78), Shade(lab, .89), Shade(lab, .51), Shade(lab, .39), Shade(lab, .27) };
    }

    std::optional<AccentShades> WindowsTheme::Shades() const
    {
        // Agentur's own are exact: a main button is filled with the second
        // lighter shade in dark and the first darker in light, and text has
        // the third lighter and the second darker.
        if (Own)
        {
            auto fill = Palette::Rgb(Own->Button), text = Palette::Rgb(Own->Accent);
            return AccentShades{ fill, text, fill, text, fill, text, text };
        }
        return Accent ? std::optional(AccentShades::Of(*Accent)) : std::nullopt;
    }

    std::vector<WindowsTheme> WindowsTheme::Owns()
    {
        std::vector<WindowsTheme> all;
        // No file's path is like these.
        for (auto const& [file, palette] : { std::pair{ L"agentur:midnight", &Palette::Midnight }, std::pair{ L"agentur:daylight", &Palette::Daylight } })
        {
            WindowsTheme theme;
            theme.File = file;
            theme.Dark = palette->Dark;
            theme.Accent = Palette::Rgb(palette->Accent);
            // Not the side: in Midnight it is as the window, which would not be seen on it.
            theme.Desktop = Palette::Rgb(palette->Card);
            theme.Own = palette;
            all.push_back(theme);
        }
        return all;
    }

    std::optional<WindowsTheme> WindowsTheme::Read(std::wstring const& file)
    {
        for (auto const& own : Owns())
            if (own.File == file) return own;
        if (file.empty() || !IsFile(file)) return std::nullopt;
        WindowsTheme theme;
        theme.File = file;
        theme.Name = NameOf(file);
        if (auto mode = Value(file, L"VisualStyles", L"AppMode"); !mode.empty()) theme.Dark = _wcsicmp(mode.c_str(), L"dark") == 0;
        // 0XC40078D4, or without the first two that say how strong it is.
        if (auto colour = Value(file, L"VisualStyles", L"ColorizationColor"); !colour.empty())
        {
            wchar_t* end = nullptr;
            auto number = wcstoul(colour.c_str(), &end, 16);
            if (end && !*end) theme.Accent = number & 0xFFFFFF;
        }
        auto contrast = Value(file, L"VisualStyles", L"HighContrast");
        theme.Contrast = !contrast.empty() && contrast != L"0";
        auto folder = FolderOf(file);
        theme.Wallpaper = Picture(Value(file, L"Control Panel\\Desktop", L"Wallpaper"), folder);
        // The first of those it changes between.
        if (theme.Wallpaper.empty()) theme.Wallpaper = Picture(Value(file, L"Slideshow", L"Item0Path"), folder);
        if (theme.Wallpaper.empty())
        {
            // "0 99 177"; black when it does not say.
            unsigned r = 0, g = 0, b = 0;
            if (swscanf_s(Value(file, L"Control Panel\\Colors", L"Background").c_str(), L"%u %u %u", &r, &g, &b) != 3) r = g = b = 0;
            theme.Desktop = (r & 0xFF) << 16 | (g & 0xFF) << 8 | (b & 0xFF);
        }
        return theme;
    }

    std::vector<WindowsTheme> WindowsTheme::In(std::wstring const& folder)
    {
        std::vector<WindowsTheme> found;
        Look(folder, true, found);
        std::erase_if(found, [](auto const& each) { return each.Contrast; });
        return found;
    }

    std::vector<WindowsTheme> WindowsTheme::Installed()
    {
        auto all = In(Expanded(L"%SystemRoot%\\Resources\\Themes"));
        auto own = In(Expanded(L"%LOCALAPPDATA%\\Microsoft\\Windows\\Themes"));
        // What Windows looks like now, and changes with it.
        std::erase_if(own, [](auto const& each) { return _wcsicmp(each.File.substr(each.File.find_last_of(L'\\') + 1).c_str(), L"Custom.theme") == 0; });
        std::sort(own.begin(), own.end(), [](auto const& a, auto const& b) { return _wcsicmp(a.Name.c_str(), b.Name.c_str()) < 0; });
        all.insert(all.end(), own.begin(), own.end());
        return all;
    }
}
