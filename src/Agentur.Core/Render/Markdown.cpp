#include "pch.h"
#include "Render/Markdown.h"
#include <md4c.h>

namespace Agentur::Core::Render
{
    namespace
    {
        void Escape(std::wstring& out, std::wstring_view text)
        {
            for (wchar_t c : text)
            {
                switch (c)
                {
                case L'&': out += L"&amp;"; break;
                case L'<': out += L"&lt;"; break;
                case L'>': out += L"&gt;"; break;
                case L'"': out += L"&quot;"; break;
                case L'\'': out += L"&#39;"; break;
                default: out += c;
                }
            }
        }

        struct Writer
        {
            std::wstring Html;

            static std::wstring_view Of(MD_ATTRIBUTE const& attribute) { return { attribute.text, attribute.size }; }

            void Link(MD_ATTRIBUTE const& address)
            {
                auto target = Of(address);
                auto starts = [&](std::wstring_view scheme)
                {
                    return target.size() > scheme.size() && _wcsnicmp(target.data(), scheme.data(), scheme.size()) == 0;
                };
                Html += starts(L"https://") || starts(L"http://") || starts(L"mailto:") ? L"<a href=\"" : L"<a data-file=\"";
                Escape(Html, target);
                Html += L"\">";
            }

            void EnterBlock(MD_BLOCKTYPE type, void* detail)
            {
                switch (type)
                {
                case MD_BLOCK_QUOTE: Html += L"<blockquote>"; break;
                case MD_BLOCK_UL: Html += L"<ul>"; break;
                case MD_BLOCK_OL:
                    Html += L"<ol start=\"" + std::to_wstring(static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start) + L"\">";
                    break;
                case MD_BLOCK_LI:
                {
                    auto item = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
                    if (!item->is_task) Html += L"<li>";
                    else Html += item->task_mark == L' ' ? L"<li class=\"task\"><input type=\"checkbox\" disabled>"
                                                         : L"<li class=\"task\"><input type=\"checkbox\" disabled checked>";
                    break;
                }
                case MD_BLOCK_HR: Html += L"<hr>"; break;
                case MD_BLOCK_H: Html += L"<h" + std::to_wstring(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level) + L">"; break;
                case MD_BLOCK_CODE:
                    Html += L"<pre><code data-lang=\"";
                    Escape(Html, Of(static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->lang));
                    Html += L"\">";
                    break;
                case MD_BLOCK_P: Html += L"<p>"; break;
                case MD_BLOCK_TABLE: Html += L"<div class=\"table\"><table>"; break;
                case MD_BLOCK_THEAD: Html += L"<thead>"; break;
                case MD_BLOCK_TBODY: Html += L"<tbody>"; break;
                case MD_BLOCK_TR: Html += L"<tr>"; break;
                case MD_BLOCK_TH:
                case MD_BLOCK_TD:
                {
                    auto align = static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align;
                    Html += type == MD_BLOCK_TH ? L"<th" : L"<td";
                    if (align == MD_ALIGN_CENTER) Html += L" class=\"center\"";
                    if (align == MD_ALIGN_RIGHT) Html += L" class=\"right\"";
                    Html += L">";
                    break;
                }
                default: break;
                }
            }

            void LeaveBlock(MD_BLOCKTYPE type, void* detail)
            {
                switch (type)
                {
                case MD_BLOCK_QUOTE: Html += L"</blockquote>"; break;
                case MD_BLOCK_UL: Html += L"</ul>"; break;
                case MD_BLOCK_OL: Html += L"</ol>"; break;
                case MD_BLOCK_LI: Html += L"</li>"; break;
                case MD_BLOCK_H: Html += L"</h" + std::to_wstring(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level) + L">"; break;
                case MD_BLOCK_CODE: Html += L"</code></pre>"; break;
                case MD_BLOCK_P: Html += L"</p>"; break;
                case MD_BLOCK_TABLE: Html += L"</table></div>"; break;
                case MD_BLOCK_THEAD: Html += L"</thead>"; break;
                case MD_BLOCK_TBODY: Html += L"</tbody>"; break;
                case MD_BLOCK_TR: Html += L"</tr>"; break;
                case MD_BLOCK_TH: Html += L"</th>"; break;
                case MD_BLOCK_TD: Html += L"</td>"; break;
                default: break;
                }
            }

            void EnterSpan(MD_SPANTYPE type, void* detail)
            {
                switch (type)
                {
                case MD_SPAN_EM: Html += L"<em>"; break;
                case MD_SPAN_STRONG: Html += L"<strong>"; break;
                case MD_SPAN_DEL: Html += L"<del>"; break;
                case MD_SPAN_CODE: Html += L"<code>"; break;
                case MD_SPAN_A: Link(static_cast<MD_SPAN_A_DETAIL*>(detail)->href); break;
                case MD_SPAN_IMG: Link(static_cast<MD_SPAN_IMG_DETAIL*>(detail)->src); break;
                default: break;
                }
            }

            void LeaveSpan(MD_SPANTYPE type)
            {
                switch (type)
                {
                case MD_SPAN_EM: Html += L"</em>"; break;
                case MD_SPAN_STRONG: Html += L"</strong>"; break;
                case MD_SPAN_DEL: Html += L"</del>"; break;
                case MD_SPAN_CODE: Html += L"</code>"; break;
                case MD_SPAN_A:
                case MD_SPAN_IMG: Html += L"</a>"; break;
                default: break;
                }
            }

            void Text(MD_TEXTTYPE type, std::wstring_view text)
            {
                switch (type)
                {
                case MD_TEXT_NULLCHAR: Html += L'\xFFFD'; break;
                case MD_TEXT_BR: Html += L"<br>"; break;
                case MD_TEXT_SOFTBR: Html += L"\n"; break;
                // The parser has checked that it is one: &name; or &#number;
                case MD_TEXT_ENTITY: Html += text; break;
                default: Escape(Html, text);
                }
            }
        };
    }

    std::wstring EscapeHtml(std::wstring_view text)
    {
        std::wstring out;
        Escape(out, text);
        return out;
    }

    std::wstring MarkdownToHtml(std::wstring_view markdown)
    {
        MD_PARSER parser{};
        parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
        parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* to) { static_cast<Writer*>(to)->EnterBlock(type, detail); return 0; };
        parser.leave_block = [](MD_BLOCKTYPE type, void* detail, void* to) { static_cast<Writer*>(to)->LeaveBlock(type, detail); return 0; };
        parser.enter_span = [](MD_SPANTYPE type, void* detail, void* to) { static_cast<Writer*>(to)->EnterSpan(type, detail); return 0; };
        parser.leave_span = [](MD_SPANTYPE type, void*, void* to) { static_cast<Writer*>(to)->LeaveSpan(type); return 0; };
        parser.text = [](MD_TEXTTYPE type, MD_CHAR const* text, MD_SIZE size, void* to)
        {
            static_cast<Writer*>(to)->Text(type, { text, size });
            return 0;
        };

        Writer writer;
        if (md_parse(markdown.data(), static_cast<MD_SIZE>(markdown.size()), &parser, &writer) != 0)
            return L"<p>" + EscapeHtml(markdown) + L"</p>";
        return writer.Html;
    }
}
