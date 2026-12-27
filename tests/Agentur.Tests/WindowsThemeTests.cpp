#include "Test.h"
#include "WindowsTheme.h"

#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>

using Agentur::Core::AccentShades;
using Agentur::Core::Palette;
using Agentur::Core::WindowsTheme;

namespace
{
    /// A folder of its own, that is gone afterwards.
    struct Folder
    {
        std::wstring Path;
        std::vector<std::wstring> Files, Folders;
        Folder()
        {
            wchar_t temp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, temp);
            wchar_t whole[MAX_PATH]{};
            GetLongPathNameW(temp, whole, MAX_PATH);
            Path = std::wstring(whole) + L"agentur-themes-" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(Path.c_str(), nullptr);
        }
        ~Folder()
        {
            for (auto const& each : Files) DeleteFileW(each.c_str());
            for (auto const& each : Folders) RemoveDirectoryW(each.c_str());
            RemoveDirectoryW(Path.c_str());
        }
        std::wstring Make(std::wstring const& name, std::string const& text)
        {
            auto path = Path + L"\\" + name;
            if (auto slash = name.find(L'\\'); slash != std::wstring::npos)
            {
                Folders.push_back(Path + L"\\" + name.substr(0, slash));
                CreateDirectoryW(Folders.back().c_str(), nullptr);
            }
            std::ofstream(path, std::ios::binary) << text;
            Files.push_back(path);
            return path;
        }
    };

    double Luminance(uint32_t rgb)
    {
        auto linear = [](uint32_t c) { double v = (c & 0xFF) / 255.0; return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
        return .2126 * linear(rgb >> 16) + .7152 * linear(rgb >> 8) + .0722 * linear(rgb);
    }
    double Contrast(double a, double b) { return (std::max(a, b) + .05) / (std::min(a, b) + .05); }
}

TEST(WindowsTheme_IsRead)
{
    Folder folder;
    auto picture = folder.Make(L"sea.jpg", "x");
    auto file = folder.Make(L"sea.theme", "; a remark\r\n[Theme]\r\nDisplayName=The sea\r\n[Control Panel\\Desktop]\r\nWallpaper=" + std::string("sea.jpg") +
                                              "\r\n[VisualStyles]\r\nColorizationColor=0XC4680081\r\nSystemMode=Light\r\nAppMode=Dark\r\n");
    auto theme = WindowsTheme::Read(file);
    CHECK(theme.has_value());
    CHECK(theme->Name == L"The sea");
    CHECK(theme->Dark == true);
    CHECK(theme->Accent == 0x680081u);
    CHECK(theme->Wallpaper == picture);
    CHECK(!theme->Desktop);
    CHECK(!theme->Contrast);
}

TEST(WindowsTheme_WithoutAPictureTheDesktopHasAColour)
{
    Folder folder;
    auto with = [&](std::string const& colours) { return WindowsTheme::Read(folder.Make(L"plain.theme", "[Control Panel\\Desktop]\r\nWallpaper=\r\n" + colours)); };
    CHECK(with("[Control Panel\\Colors]\r\nBackground=0 99 177\r\n")->Desktop == 0x0063B1u);
    CHECK(with("")->Desktop == 0u);
    CHECK(with("[Control Panel\\Colors]\r\nBackground=blue\r\n")->Desktop == 0u);
}

TEST(WindowsTheme_WhatIsMissingIsLeftOut)
{
    Folder folder;
    CHECK(!WindowsTheme::Read(folder.Path + L"\\none.theme"));
    CHECK(!WindowsTheme::Read(L""));
    CHECK(!WindowsTheme::Read(folder.Path));
    auto theme = WindowsTheme::Read(folder.Make(L"old one.theme", "[VisualStyles]\r\nColorizationColor=blue\r\n[Control Panel\\Desktop]\r\nWallpaper=gone.jpg\r\n"));
    CHECK(theme.has_value());
    CHECK(theme->Name == L"old one");
    CHECK(!theme->Dark && !theme->Accent && theme->Wallpaper.empty());
}

TEST(WindowsTheme_APictureElsewhereIsNotFetched)
{
    Folder folder;
    for (auto path : { "\\\\server\\share\\a.jpg", "//server/share/a.jpg", "\\\\?\\UNC\\server\\a.jpg", "http://server/a.jpg", "%ThemeDir%\\\\..\\gone.jpg" })
    {
        auto theme = WindowsTheme::Read(folder.Make(L"far.theme", std::string("[Control Panel\\Desktop]\r\nWallpaper=") + path + "\r\n"));
        CHECK(theme && theme->Wallpaper.empty());
    }
}

TEST(WindowsTheme_ASlideshowGivesItsFirst)
{
    Folder folder;
    auto picture = folder.Make(L"one.jpg", "x");
    auto theme = WindowsTheme::Read(folder.Make(L"many.theme", "[Control Panel\\Desktop]\r\nWallpaper=\r\n[Slideshow]\r\nItem0Path=%ThemeDir%one.jpg\r\n"));
    CHECK(theme && theme->Wallpaper == picture);
}

TEST(WindowsTheme_ThoseInFoldersAreFoundAndContrastIsNot)
{
    Folder folder;
    folder.Make(L"a.theme", "[Theme]\r\nDisplayName=A\r\n");
    folder.Make(L"contrast.theme", "[VisualStyles]\r\nHighContrast=1\r\n");
    folder.Make(L"notes.txt", "x");
    folder.Make(L"pack\\b.theme", "[Theme]\r\nDisplayName=B\r\n");
    CHECK_EQ(size_t{ 2 }, WindowsTheme::In(folder.Path).size());
    CHECK(WindowsTheme::In(folder.Path + L"\\none").empty());
}

TEST(WindowsTheme_TextOnEveryAccentCanBeRead)
{
    for (uint32_t accent : { 0x0078D4u, 0x680081u, 0xD0000Cu, 0x459BACu, 0x506773u, 0xFFFF00u, 0x000000u, 0xFFFFFFu, 0x00FF00u })
    {
        auto shades = AccentShades::Of(accent);
        CHECK_EQ(accent, shades.Base);
        // White on it in light, black on it in dark.
        CHECK(Contrast(1, Luminance(shades.Dark1)) >= 4.5);
        CHECK(Contrast(0, Luminance(shades.Light2)) >= 4.5);
        CHECK(Luminance(shades.Light3) > Luminance(shades.Light2) && Luminance(shades.Light2) > Luminance(shades.Light1) && Luminance(shades.Light1) > Luminance(shades.Dark1));
        CHECK(Luminance(shades.Dark1) > Luminance(shades.Dark2) && Luminance(shades.Dark2) > Luminance(shades.Dark3));
    }
}

TEST(WindowsTheme_AgentursOwnAreFoundByName)
{
    auto owns = WindowsTheme::Owns();
    CHECK_EQ(size_t{ 2 }, owns.size());
    CHECK(owns[0].Dark == true && owns[1].Dark == false);
    for (auto const& each : owns)
    {
        auto read = WindowsTheme::Read(each.File);
        CHECK(read && *read == each);
        CHECK(read && read->Wallpaper.empty() && !read->Contrast);
        // The colours are exact, and not shades made of them.
        auto shades = each.Shades();
        CHECK(shades.has_value());
        CHECK_EQ(Palette::Rgb(each.Own->Button), each.Own->Dark ? shades->Light2 : shades->Dark1);
        CHECK_EQ(Palette::Rgb(each.Own->Accent), each.Own->Dark ? shades->Light3 : shades->Dark2);
    }
    CHECK(!WindowsTheme::Read(L"agentur:none"));
}

TEST(WindowsTheme_TextInAgentursOwnCanBeRead)
{
    // A colour over another, as strong as it says.
    auto over = [](uint32_t colour, uint32_t ground)
    {
        double part = (colour & 0xFF) / 255.0;
        uint32_t mixed = 0;
        for (int shift : { 24, 16, 8 }) mixed |= static_cast<uint32_t>(std::lround((colour >> shift & 0xFF) * part + (ground >> shift & 0xFF) * (1 - part))) << shift;
        return mixed | 0xFF;
    };
    for (auto const* p : { &Palette::Midnight, &Palette::Daylight })
    {
        auto contrast = [](uint32_t a, uint32_t b) { return Contrast(Luminance(Palette::Rgb(a)), Luminance(Palette::Rgb(b))); };
        for (auto text : { p->Text, p->Second, p->Accent, p->Good, p->Waiting, p->Bad, p->Keyword, p->String, p->Comment, p->Number, p->Function, p->Variable })
        {
            for (auto ground : { p->Window, p->Side, p->Menu, p->Card, p->Code }) CHECK(contrast(text, ground) >= 4.5);
        }
        for (auto text : { p->Text, p->Second })
            for (auto ground : { p->Window, p->Side, p->Menu })
                for (auto row : { p->Hover, p->Selected }) CHECK(contrast(text, over(row, ground)) >= 4.5);
        for (auto code : { p->Text, p->Keyword, p->String, p->Comment, p->Number, p->Function, p->Variable })
        {
            for (auto line : { p->In, p->Out }) CHECK(contrast(code, over(line, p->Code)) >= 4.5);
            // Fainter than at GitHub in Midnight.
            for (auto part : { p->InPart, p->OutPart }) CHECK(contrast(code, over(part, over(part == p->InPart ? p->In : p->Out, p->Code))) >= 3.5);
        }
        CHECK(contrast(p->OnButton, p->Button) >= 4.5);
    }
}

TEST(WindowsTheme_ThePagesGetEveryColour)
{
    auto css = Palette::Midnight.Css();
    auto has = [&](wchar_t const* name, wchar_t const* colour) { return std::find(css.begin(), css.end(), std::pair<std::wstring, std::wstring>(name, colour)) != css.end(); };
    CHECK(has(L"--ground", L"#24292eff"));
    CHECK(has(L"--menu", L"#1f2428ff"));
    CHECK(has(L"--in", L"#28a74526"));
    CHECK(has(L"--card", L"#2f363dff"));
    CHECK(has(L"--code", L"#1f2428ff"));
}
