#include "pch.h"
#include "Look.h"

#include <functional>
#include <shlwapi.h>
#include "Backdrop.h"
#include "CommandLine.h"
#include "Trace.h"
#include "Native/Shell.h"
#include "Native/TextScale.h"

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using winrt::Microsoft::UI::Windowing::TitleBarTheme;
using winrt::Windows::UI::ViewManagement::UIColorType;

namespace Agentur::Look
{
    namespace
    {
        std::wstring s_file;
        std::optional<Core::WindowsTheme> s_theme;
        int s_version{ 0 };

        Windows::UI::Color ColourOf(uint32_t rgb)
        {
            return { 255, static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb) };
        }

        std::wstring Css(Windows::UI::Color const& c)
        {
            wchar_t text[8];
            swprintf_s(text, L"#%02x%02x%02x", c.R, c.G, c.B);
            return text;
        }

        bool Contrast()
        {
            HIGHCONTRASTW contrast{ sizeof(contrast) };
            return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON);
        }

        /// The colours, when one of Agentur's own themes is on show. Not when
        /// --theme asks for the other of light and dark.
        Core::Palette const* Own()
        {
            if (!s_theme || !s_theme->Own) return nullptr;
            auto forced = CommandLine::Value(L"--theme");
            return forced && (_wcsicmp(forced->c_str(), L"dark") == 0) != s_theme->Own->Dark ? nullptr : s_theme->Own;
        }

        Windows::UI::Color Whole(uint32_t rgba)
        {
            auto colour = ColourOf(Core::Palette::Rgb(rgba));
            colour.A = static_cast<uint8_t>(rgba);
            return colour;
        }

        /// The theme dictionaries for dark or light, in this one and those in it.
        void Find(ResourceDictionary const& in, bool dark, std::vector<ResourceDictionary>& found)
        {
            for (auto name : dark ? std::vector{ L"Dark", L"Default" } : std::vector{ L"Light" })
                if (auto one = in.ThemeDictionaries().TryLookup(box_value(name)).try_as<ResourceDictionary>()) found.push_back(one);
            for (auto const& merged : in.MergedDictionaries()) Find(merged, dark, found);
        }

        /// WinUI keeps one to itself: that of ordinary text, in the one of light
        /// and dark that Windows had at the start. It refuses another colour for
        /// as long as the process lives. What it has is close to the palette's,
        /// and the rest is not to be left half done for it.
        bool Give(Media::SolidColorBrush const& brush, Windows::UI::Color const& colour)
        {
            try
            {
                brush.Color(colour);
                return true;
            }
            catch (hresult_access_denied const&)
            {
                return false;
            }
        }

        /// Gives Windows' controls a palette, or takes it away again. Most of
        /// their brushes are other names for a few, and the same objects: to
        /// put new ones beside those would change the few and nothing that
        /// is made of them. So the brushes themselves get another colour. The
        /// accent is not among them: it has resources of its own (Colour).
        void Dye(Core::Palette const* p)
        {
            static std::vector<std::function<void()>> undo;
            for (auto each = undo.rbegin(); each != undo.rend(); ++each) (*each)();
            undo.clear();
            if (!p) return;

            std::vector<ResourceDictionary> dictionaries;
            Find(Application::Current().Resources(), p->Dark, dictionaries);
            auto brushes = [&](wchar_t const* key, auto&& change)
            {
                bool any = false;
                for (auto const& each : dictionaries)
                    if (auto brush = each.TryLookup(box_value(key))) any = change(brush) || any;
                // A later WinUI may name them otherwise.
                if (!any) Trace::Log(std::wstring(L"look: no brush ") + key);
            };
            for (auto const& [key, colour] : std::initializer_list<std::pair<wchar_t const*, uint32_t>>{
                     { L"TextFillColorPrimaryBrush", p->Text }, { L"TextFillColorSecondaryBrush", p->Second }, { L"TextFillColorTertiaryBrush", p->Second },
                     { L"TextOnAccentFillColorPrimaryBrush", p->OnButton }, { L"TextOnAccentFillColorSecondaryBrush", p->OnButton },
                     { L"ControlFillColorDefaultBrush", p->Card }, { L"ControlFillColorSecondaryBrush", p->Hover }, { L"ControlFillColorTertiaryBrush", p->Selected },
                     { L"ControlFillColorInputActiveBrush", p->Window }, { L"SubtleFillColorSecondaryBrush", p->Hover }, { L"SubtleFillColorTertiaryBrush", p->Selected },
                     { L"ControlStrokeColorDefaultBrush", p->Edge }, { L"ControlStrokeColorSecondaryBrush", p->Edge }, { L"ControlStrongStrokeColorDefaultBrush", p->Second },
                     { L"ControlStrongFillColorDefaultBrush", p->Second }, { L"CardStrokeColorDefaultBrush", p->Edge }, { L"CardStrokeColorDefaultSolidBrush", p->Edge },
                     { L"SurfaceStrokeColorDefaultBrush", p->Edge }, { L"SurfaceStrokeColorFlyoutBrush", p->Edge }, { L"DividerStrokeColorDefaultBrush", p->Edge },
                     { L"CardBackgroundFillColorDefaultBrush", p->Card }, { L"CardBackgroundFillColorSecondaryBrush", p->Card }, { L"LayerFillColorAltBrush", p->Menu },
                     { L"SolidBackgroundFillColorBaseBrush", p->Menu }, { L"SolidBackgroundFillColorSecondaryBrush", p->Menu }, { L"SolidBackgroundFillColorTertiaryBrush", p->Menu },
                     { L"SolidBackgroundFillColorQuarternaryBrush", p->Menu }, { L"SystemFillColorSuccessBrush", p->Good }, { L"SystemFillColorCautionBrush", p->Waiting },
                     { L"SystemFillColorCriticalBrush", p->Bad }, { L"DotOrange", p->Waiting }, { L"DotGreen", p->Good },
                     { L"SideBackground", p->Side }, { L"NavigationViewItemBackgroundSelected", p->Selected },
                     { L"NavigationViewItemBackgroundSelectedPointerOver", p->Selected },
                     // Under a menu there is acrylic of the window's own.
                     { L"DesktopAcrylicTransparentBrush", p->Menu } })
                brushes(key, [&](auto const& found)
                {
                    auto brush = found.template try_as<Media::SolidColorBrush>();
                    if (!brush) return false;
                    if (auto was = brush.Color(); Give(brush, Whole(colour))) undo.push_back([brush, was] { Give(brush, was); });
                    return true;
                });
            // The edge of buttons and boxes, which is darker or lighter below.
            for (auto key : { L"ControlElevationBorderBrush", L"CircleElevationBorderBrush", L"TextControlElevationBorderBrush" })
                brushes(key, [&](auto const& found)
                {
                    auto brush = found.template try_as<Media::LinearGradientBrush>();
                    if (!brush) return false;
                    for (auto const& stop : brush.GradientStops())
                    {
                        undo.push_back([stop, was = stop.Color()] { stop.Color(was); });
                        stop.Color(Whole(p->Edge));
                    }
                    return true;
                });
            // Lists that open, tips, and the left side when it lies over the
            // chat: one colour and nothing through it.
            for (auto const& [key, colour] : { std::pair{ L"AcrylicInAppFillColorDefaultBrush", p->Menu }, std::pair{ L"AcrylicBackgroundFillColorDefaultBrush", p->Menu },
                                               std::pair{ L"SideOverBackground", p->Side } })
                brushes(key, [&](auto const& found)
                {
                    auto brush = found.template try_as<Media::AcrylicBrush>();
                    if (!brush) return false;
                    undo.push_back([brush, was = brush.FallbackColor(), always = brush.AlwaysUseFallback()] { brush.FallbackColor(was); brush.AlwaysUseFallback(always); });
                    brush.FallbackColor(Whole(colour));
                    brush.AlwaysUseFallback(true);
                    return true;
                });
        }

        /// Windows' controls take the accent from these.
        void Colour(std::optional<Core::AccentShades> const& accent)
        {
            auto resources = Application::Current().Resources();
            auto shades = accent.value_or(Core::AccentShades{});
            for (auto [key, shade] : { std::pair{ L"SystemAccentColor", shades.Base }, std::pair{ L"SystemAccentColorLight1", shades.Light1 }, std::pair{ L"SystemAccentColorLight2", shades.Light2 },
                                       std::pair{ L"SystemAccentColorLight3", shades.Light3 }, std::pair{ L"SystemAccentColorDark1", shades.Dark1 }, std::pair{ L"SystemAccentColorDark2", shades.Dark2 },
                                       std::pair{ L"SystemAccentColorDark3", shades.Dark3 } })
            {
                auto name = box_value(key);
                if (accent) resources.Insert(name, box_value(ColourOf(shade)));
                else resources.TryRemove(name);
            }
        }
    }

    void Choose(std::wstring const& file)
    {
        if (file == s_file) return;
        s_file = file;
        auto accent = s_theme ? s_theme->Shades() : std::nullopt;
        auto own = Own();
        s_theme = Core::WindowsTheme::Read(file);
        if (!file.empty() && !s_theme) Trace::Log(L"look: the theme is not there any more");
        if (auto now = s_theme ? s_theme->Shades() : std::nullopt; now != accent) Colour(now);
        if (Own() != own) Dye(Own());
        ++s_version;
    }

    int Version() { return s_version; }
    void Changed() { ++s_version; }

    void Tell(Core::Json::Value& message)
    {
        // On a picture a shade further from it, and no text that is fainter
        // than the secondary.
        bool picture = s_theme && !s_theme->Wallpaper.empty();
        Windows::UI::Color light, dark;
        if (s_theme && s_theme->Accent)
        {
            auto shades = *s_theme->Shades();
            light = ColourOf(picture ? shades.Dark2 : shades.Dark1);
            dark = ColourOf(picture ? shades.Light3 : shades.Light2);
        }
        else
        {
            Windows::UI::ViewManagement::UISettings settings;
            light = settings.GetColorValue(picture ? UIColorType::AccentDark2 : UIColorType::AccentDark1);
            dark = settings.GetColorValue(picture ? UIColorType::AccentLight3 : UIColorType::AccentLight2);
        }
        message.Set(L"accentLight", Css(light));
        message.Set(L"accentDark", Css(dark));
        message.Set(L"picture", picture);
        // Without them the pages have WinUI's. A contrast theme is the
        // browser's to put in their place.
        if (auto own = Own())
        {
            auto colours = Core::Json::Value::MakeObject();
            for (auto const& [name, colour] : own->Css()) colours.Set(name, colour);
            message.Set(L"colours", colours);
        }
    }

    Core::WindowsTheme OfWindows()
    {
        Core::WindowsTheme theme;
        theme.Dark = Native::Shell::AppsAreDark();
        auto accent = Windows::UI::ViewManagement::UISettings().GetColorValue(UIColorType::Accent);
        theme.Accent = static_cast<uint32_t>(accent.R << 16 | accent.G << 8 | accent.B);
        wchar_t picture[MAX_PATH]{};
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, ARRAYSIZE(picture), picture, 0)) theme.Wallpaper = picture;
        if (theme.Wallpaper.empty())
        {
            auto colour = GetSysColor(COLOR_DESKTOP);
            theme.Desktop = static_cast<uint32_t>(GetRValue(colour) << 16 | GetGValue(colour) << 8 | GetBValue(colour));
        }
        return theme;
    }

    UIElement Tile(Core::WindowsTheme const& theme)
    {
        // The small window is in the theme's colours, whatever Agentur has now.
        auto tile = Markup::XamlReader::Load(LR"(<StackPanel xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Width="144" Margin="0,0,0,2" Spacing="6">
            <Grid Height="90" CornerRadius="4">
                <Border CornerRadius="4" />
                <Border CornerRadius="4" BorderThickness="1" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" />
                <Border Width="56" Height="38" Margin="0,0,8,8" HorizontalAlignment="Right" VerticalAlignment="Bottom" CornerRadius="4" BorderThickness="1" BorderBrush="#40808080">
                    <StackPanel Margin="7,7,7,0" Spacing="4">
                        <Border Height="3" Width="28" CornerRadius="1.5" HorizontalAlignment="Left" Opacity="0.6" />
                        <Border Height="3" CornerRadius="1.5" Opacity="0.35" />
                        <Border Height="8" Width="20" CornerRadius="2" HorizontalAlignment="Right" />
                    </StackPanel>
                </Border>
            </Grid>
            <TextBlock Style="{StaticResource SecondaryCaption}" Margin="4,0" TextAlignment="Center" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap" />
        </StackPanel>)").as<StackPanel>();
        bool dark = theme.Dark.value_or(Native::Shell::AppsAreDark());
        auto shades = theme.Shades().value_or(Core::AccentShades::Of(0x0078D4));
        auto brush = [](uint32_t rgb) { return Media::SolidColorBrush(ColourOf(rgb)); };
        auto ground = brush(dark ? 0x202020 : 0xF3F3F3), text = brush(dark ? 0xFFFFFF : 0x000000);
        if (theme.Own)
        {
            ground = brush(Core::Palette::Rgb(theme.Own->Window));
            text = brush(Core::Palette::Rgb(theme.Own->Text));
        }

        auto desktop = tile.Children().GetAt(0).as<Grid>();
        auto all = desktop.Children();
        // Also what there is while the picture is read, or without one.
        desktop.Background(brush(theme.Desktop.value_or(dark ? 0x3A3A3A : 0xDADADA)));
        if (!theme.Wallpaper.empty())
        {
            wchar_t link[4096]{};
            DWORD length = ARRAYSIZE(link);
            // As a link: a name may have # or % in it.
            if (SUCCEEDED(UrlCreateFromPathW(theme.Wallpaper.c_str(), link, &length, 0)))
            {
                Media::Imaging::BitmapImage image;
                image.DecodePixelType(Media::Imaging::DecodePixelType::Logical);
                // Wide ones are cut at the sides, and have the height.
                image.DecodePixelHeight(90);
                // Windows keeps the desktop's under one name.
                image.CreateOptions(Media::Imaging::BitmapCreateOptions::IgnoreImageCache);
                image.UriSource(Windows::Foundation::Uri(link));
                // At once: it is not read before something shows it.
                Media::ImageBrush shown;
                shown.Stretch(Media::Stretch::UniformToFill);
                shown.ImageSource(image);
                all.GetAt(0).as<Border>().Background(shown);
            }
        }
        auto window = all.GetAt(2).as<Border>();
        window.Background(ground);
        auto lines = window.Child().as<StackPanel>().Children();
        lines.GetAt(0).as<Border>().Background(text);
        lines.GetAt(1).as<Border>().Background(text);
        lines.GetAt(2).as<Border>().Background(brush(dark ? shades.Light2 : shades.Dark1));
        tile.Children().GetAt(1).as<TextBlock>().Text(theme.Name);
        return tile;
    }

    void Dresser::Use(Window const& window, Grid const& root)
    {
        m_window = window;
        m_root = root;
        m_buttons = window.AppWindow().TitleBar().PreferredTheme();
        m_mica = window.SystemBackdrop();
        // A theme that does not say light or dark has what Windows has.
        root.ActualThemeChanged([this](auto&&, auto&&) { Hang(m_picture, m_ground); });
        // A contrast theme comes before the one chosen here.
        m_settings = Microsoft::UI::System::ThemeSettings::CreateForWindowId(window.AppWindow().Id());
        m_settings.Changed([this](auto&&, auto&&) { Follow(); });
        Follow();
    }

    void Dresser::Follow()
    {
        if (!m_root) return;
        bool changed = std::exchange(m_version, s_version) != s_version;
        // --theme is for looking at the other one, and stays.
        auto mode = s_theme && !CommandLine::Value(L"--theme") ? s_theme->Dark : std::nullopt;
        auto wanted = !mode ? ElementTheme::Default : *mode ? ElementTheme::Dark : ElementTheme::Light;
        if (m_root.RequestedTheme() != wanted) m_root.RequestedTheme(wanted);
        // The caption buttons follow Windows by themselves, but not this.
        m_window.AppWindow().TitleBar().PreferredTheme(!mode ? m_buttons : *mode ? TitleBarTheme::Dark : TitleBarTheme::Light);
        bool contrast = Contrast();
        Hang(s_theme && !contrast ? s_theme->Wallpaper : std::wstring(), Own() && !contrast ? std::optional(Core::Palette::Rgb(Own()->Window)) : std::nullopt);
        if (changed) Native::TextScale::Refresh(m_root);
    }

    void Dresser::Hang(std::wstring const& picture, std::optional<uint32_t> ground)
    {
        bool dark = m_root.ActualTheme() == ElementTheme::Dark;
        if (picture == m_picture && ground == m_ground && (picture.empty() || dark == m_dark)) return;
        m_picture = picture;
        m_ground = ground;
        m_dark = dark;
        auto behind = ground ? PlainBackdrop(*ground) : picture.empty() ? nullptr : PictureBackdrop(picture, dark);
        // Without a picture as it was: Mica.
        m_window.SystemBackdrop(behind ? behind : m_mica);
    }
}
