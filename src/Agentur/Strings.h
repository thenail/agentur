#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

/// Translated text for what the code builds itself; what XAML shows as-is
/// comes through x:Uid instead. Both read Strings\<language>\Resources.resw,
/// falling back to English.
namespace Agentur::Strings
{
    /// Follows the language Windows' own menus are in, or --lang. Both
    /// processes call it first thing.
    void UseDisplayLanguage();

    /// The one in use, such as "sv-SE".
    std::wstring Language();

    /// The string for a key; the key itself if there is none, so a missing
    /// translation shows on screen instead of as a blank.
    std::wstring Get(wchar_t const* key);

    /// Get, with {0}, {1}, ... replaced by the arguments.
    std::wstring Format(wchar_t const* key, std::initializer_list<std::wstring_view> args);

    /// What a project is called (Core::Central::NameOf).
    std::wstring Project(std::wstring const& folder, bool full = false);

    /// What an agent's effort level is called; one that is not known, by its
    /// own name.
    std::wstring Effort(std::wstring const& level);

    /// What a mode (Agents::Mode) is called: Agentur's word for one it
    /// knows, or else the agent's name for it, or its own.
    std::wstring Mode(std::wstring const& value, std::wstring const& name = {});
}
