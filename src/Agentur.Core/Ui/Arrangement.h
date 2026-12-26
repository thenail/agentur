#pragma once

#include <vector>

/// Where up to four chats stand in the window (DESIGN.md section 8).
namespace Agentur::Core::Ui
{
    struct Arrangement
    {
        static constexpr int Most = 4;
        /// What a chat needs, in DIPs.
        static constexpr double Wide = 420, High = 360;

        struct Place
        {
            bool Shown{ false };
            int Row{ 0 }, Column{ 0 }, Columns{ 1 };
            bool operator==(Place const&) const = default;
        };
        int Rows{ 1 }, Columns{ 1 };
        /// There is not room for all: only the active one is shown, and the
        /// others wait as tabs.
        bool Tabs{ false };
        std::vector<Place> Places;
        bool operator==(Arrangement const&) const = default;

        /// Side by side, then two by two.
        static Arrangement Of(int chats, int active, double width, double height);
    };
}
