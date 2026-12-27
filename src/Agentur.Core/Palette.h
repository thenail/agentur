#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Agentur::Core
{
    /// The colours of one of Agentur's own themes (DESIGN.md section 8), as
    /// 0xRRGGBBAA. The window's controls and the pages both take them from
    /// here, so that the two cannot differ.
    struct Palette
    {
        bool Dark;
        uint32_t Window, Side, Menu, Card, Code, Hover, Selected, Edge;
        uint32_t Text, Second, Accent, Button, OnButton, Good, Waiting, Bad;
        uint32_t In, InPart, Out, OutPart;
        uint32_t Keyword, String, Comment, Number, Function, Variable;

        /// Midnight is from GitHub's theme for VS Code
        /// (third_party\github-vscode-theme), Daylight from its Primer (third_party\primer).
        static Palette const Midnight, Daylight;

        /// For the pages: chat.css's names and their colours.
        std::vector<std::pair<std::wstring, std::wstring>> Css() const;
        /// Without how strong it is: 0xRRGGBB.
        static constexpr uint32_t Rgb(uint32_t colour) { return colour >> 8; }
    };
}
