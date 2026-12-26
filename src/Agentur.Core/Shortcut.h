#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace Agentur::Core
{
    /// A key pressed together with others, that works everywhere in Windows
    /// (RegisterHotKey). In the settings as "Ctrl+Alt+Space".
    struct Shortcut
    {
        unsigned Modifiers{ 0 }; // MOD_...
        unsigned Key{ 0 };       // VK_...
        bool operator==(Shortcut const&) const = default;

        /// One that can be taken: a letter, a digit, Space or a function key,
        /// with Ctrl, Alt or the Windows key; not one that Windows or most
        /// programs have a use for.
        static std::optional<Shortcut> From(std::wstring_view text);
        static std::optional<Shortcut> Of(unsigned modifiers, unsigned key);
        std::wstring Text() const;
    };
}
