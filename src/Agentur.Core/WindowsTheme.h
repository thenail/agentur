#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "Palette.h"

namespace Agentur::Core
{
    /// An accent colour, 0xRRGGBB, in the shades that Windows makes of one.
    struct AccentShades
    {
        uint32_t Base{}, Light1{}, Light2{}, Light3{}, Dark1{}, Dark2{}, Dark3{};

        /// Each shade is as light whatever the colour, so that text on it,
        /// and it on a page, can be read.
        static AccentShades Of(uint32_t rgb);
        bool operator==(AccentShades const&) const = default;
    };

    /// What Agentur can use of one of Windows' themes: a .theme file, as they
    /// are kept by Windows and by those that the user has installed. Or one of
    /// Agentur's own, which have a name in the file's place.
    struct WindowsTheme
    {
        std::wstring File;
        std::wstring Name;
        /// Older ones do not say.
        std::optional<bool> Dark;
        std::optional<uint32_t> Accent;
        /// A picture on this PC that was there when the theme was read, or empty.
        std::wstring Wallpaper;
        /// The desktop's colour, where there is no picture.
        std::optional<uint32_t> Desktop;
        /// A contrast theme: those are Windows' own to apply.
        bool Contrast{ false };
        /// One of Agentur's own has all its colours here.
        Palette const* Own{ nullptr };
        bool operator==(WindowsTheme const&) const = default;

        /// The accent in its shades, if it has one.
        std::optional<AccentShades> Shades() const;

        /// Agentur's own, dark and light. Their names are the window's to give.
        static std::vector<WindowsTheme> Owns();
        /// Nothing if there is no such theme any more.
        static std::optional<WindowsTheme> Read(std::wstring const& file);
        /// Those there are to choose from, Windows' own first.
        static std::vector<WindowsTheme> Installed();
        /// The themes in a folder, and in the folders in it.
        static std::vector<WindowsTheme> In(std::wstring const& folder);
    };
}
