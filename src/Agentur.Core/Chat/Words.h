#pragma once

#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include "Json.h"

/// Turning what the agents' protocols call things into words (DESIGN.md
/// section 8, "No technical text").
namespace Agentur::Core::Chat
{
    /// Looks a text up in the user's language: the key in strings.csv, and
    /// what goes in its {0}, {1}...
    using Say = std::function<std::wstring(wchar_t const*, std::initializer_list<std::wstring_view>)>;

    /// A name from a protocol as words: "file_path" is "File path",
    /// "mcp__blender__get_scene" is "Blender · Get scene".
    std::wstring Humanize(std::wstring_view name);

    /// Without the notes in tags that agents are given behind the scenes, such
    /// as reminders. Only tags with a - or _ in their name, which HTML's own
    /// never have; what a person wrote about <div> is left alone.
    std::wstring WithoutNotes(std::wstring_view text);

    /// What the user has written themselves in the message box, when the app
    /// put `put` there last. All of it once they have changed that.
    std::wstring OwnWords(std::wstring const& written, std::wstring const& put);

    /// The last part of a path.
    std::wstring FileName(std::wstring_view path);

    /// A path as seen from the project's folder, when it is inside it.
    std::wstring ShortPath(std::wstring_view path, std::wstring_view folder);

    /// Control characters and overrides of the text's direction made visible,
    /// so a command cannot look like another one.
    std::wstring Visible(std::wstring_view text);

    /// "1.2 MB".
    std::wstring Bytes(long long size);

    /// 420000 as "420,000" or "420 000", as Windows writes numbers.
    std::wstring Grouped(double number);
    /// "459 tokens".
    std::wstring TokensText(double number, Say const& say);
    /// "51.9k", "356k", "3.5M": where the size is enough.
    std::wstring Rounded(double number);
    /// "51.9k tokens"
    std::wstring TokensRounded(double number, Say const& say);

    /// Whether a text is itself JSON, as many MCP tools answer.
    bool IsData(std::wstring_view text);

    /// Anything at all, as blocks for the chat page: fields with their names,
    /// lists, tables. The one way to show what there is no wording for.
    ///
    /// complete: nothing is left out or tidied, for what the user is asked to
    /// allow.
    Json::Value WriteOut(Json::Value const& value, Say const& say, bool complete = false);
}
