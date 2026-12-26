#pragma once

#include <optional>
#include <string>
#include "Json.h"
#include "WindowsTheme.h"

// The look that the user has chosen for Agentur in Settings: one of Windows'
// themes, whatever Windows itself has now. For the UI process; the panel by
// the tray icon has Panel::Choose.

namespace Agentur::Look
{
    /// The theme in this file, or one of Agentur's own, from now on; empty, or gone, is Windows' own.
    /// The windows are to be told: Dresser::Follow.
    void Choose(std::wstring const& file);

    /// Another number each time the colours are others.
    int Version();
    /// Windows has another accent colour.
    void Changed();

    /// Puts the colours in a message to a page.
    void Tell(Core::Json::Value& message);

    /// What Windows itself has now, without a file or a name.
    Core::WindowsTheme OfWindows();
    /// A theme to choose, as Windows Settings shows one: its picture, a small
    /// window in its colours, and its name.
    winrt::Microsoft::UI::Xaml::UIElement Tile(Core::WindowsTheme const& theme);

    /// Dresses one window: light or dark, the accent, and the picture behind
    /// everything in it.
    class Dresser
    {
    public:
        void Use(winrt::Microsoft::UI::Xaml::Window const& window, winrt::Microsoft::UI::Xaml::Controls::Grid const& root);
        /// As has been chosen by now.
        void Follow();

    private:
        void Hang(std::wstring const& picture, std::optional<uint32_t> ground);

        winrt::Microsoft::UI::Xaml::Window m_window{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::Grid m_root{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::SystemBackdrop m_mica{ nullptr };
        winrt::Microsoft::UI::System::ThemeSettings m_settings{ nullptr };
        winrt::Microsoft::UI::Windowing::TitleBarTheme m_buttons{};
        std::wstring m_picture;
        std::optional<uint32_t> m_ground;
        bool m_dark{ false };
        int m_version{ 0 };
    };
}
