#pragma once

#include "CommandLine.h"
#include "Json.h"
#include "Look.h"
#include "Settings.h"

#include <winrt/Windows.UI.ViewManagement.h>

// Windows' "Text size" (Settings > Accessibility). WinUI's own text follows
// it by itself; a page is told, and grows if its browser has not done so.

namespace Agentur::Native::TextScale
{
    /// --text=1.5: another size, for looking at it without changing Windows'.
    inline double Now()
    {
        if (auto given = CommandLine::Value(L"--text")) return _wtof(given->c_str());
        return winrt::Windows::UI::ViewManagement::UISettings().TextScaleFactor();
    }

    /// The user's own choice in Settings, for the UI process: 1.1 for 110 %.
    inline double Chosen{ 1 };

    /// Windows' controls and the styles in App.xaml take their size from
    /// these. What is open already is to be told: Refresh.
    inline void Choose(int percent)
    {
        if (Chosen == percent / 100.0) return;
        Chosen = percent / 100.0;
        auto resources = winrt::Microsoft::UI::Xaml::Application::Current().Resources();
        for (auto [key, size] : { std::pair{ L"ControlContentThemeFontSize", 14.0 }, std::pair{ L"ContentControlFontSize", 14.0 }, std::pair{ L"ToolTipContentThemeFontSize", 12.0 },
                                  std::pair{ L"CaptionSize", 12.0 }, std::pair{ L"BodySize", 14.0 }, std::pair{ L"SubtitleSize", 20.0 }, std::pair{ L"TitleSize", 28.0 } })
            resources.Insert(winrt::box_value(key), winrt::box_value(size * Chosen));
    }

    /// Theme resources are looked up anew when the theme changes, and only then.
    inline void Refresh(winrt::Microsoft::UI::Xaml::FrameworkElement const& root)
    {
        using winrt::Microsoft::UI::Xaml::ElementTheme;
        auto was = root.RequestedTheme();
        root.RequestedTheme(root.ActualTheme() == ElementTheme::Dark ? ElementTheme::Light : ElementTheme::Dark);
        root.RequestedTheme(was);
    }

    /// Puts both in a message to a page, with the screen's own scale and the
    /// colours it is to have.
    inline void Tell(Core::Json::Value& hello, winrt::Microsoft::UI::Xaml::XamlRoot const& root)
    {
        hello.Set(L"textScale", Now());
        hello.Set(L"size", Chosen);
        hello.Set(L"scale", root ? root.RasterizationScale() : 1.0);
        Look::Tell(hello);
    }

    /// When it is another size, or has other colours, while the page is open.
    inline Core::Json::Value Message(winrt::Microsoft::UI::Xaml::XamlRoot const& root)
    {
        auto message = Core::Json::Value::MakeObject();
        message.Set(L"type", L"size");
        Tell(message, root);
        return message;
    }
}
