#pragma once

#include <string>
#include <string_view>

namespace Agentur::Core::Render
{
    /// An answer's Markdown (GitHub's kind) as HTML for the chat page.
    ///
    /// The text is untrusted (DESIGN.md section 13): HTML in it is shown as
    /// written, never as HTML. Only https, http and mailto become links; any
    /// other address is taken as a file and left in data-file for the page to
    /// ask the app about. Pictures by address become links.
    std::wstring MarkdownToHtml(std::wstring_view markdown);

    std::wstring EscapeHtml(std::wstring_view text);
}
