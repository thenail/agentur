#include "pch.h"
#include "Render/Markdown.h"
#include <algorithm>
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
            /// Where the table cell that is being written begins.
            size_t m_cell{ 0 };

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
                    m_cell = Html.size();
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
                case MD_BLOCK_TD:
                    // The only way there is to break a line in a table.
                    for (std::wstring_view mark : { L"&lt;br&gt;", L"&lt;br/&gt;", L"&lt;br /&gt;" })
                        for (size_t at = m_cell; (at = Html.find(mark, at)) != std::wstring::npos;)
                        {
                            if (at >= 6 && Html.compare(at - 6, 6, L"<code>") == 0) at += mark.size();
                            else Html.replace(at, mark.size(), L"<br>");
                        }
                    Html += L"</td>";
                    break;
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
                // Kept as written, as in other chats.
                case MD_TEXT_SOFTBR: Html += L"<br>\n"; break;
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

    namespace
    {
        std::wstring_view Bare(std::wstring_view line)
        {
            auto from = line.find_first_not_of(L" \t\r"), to = line.find_last_not_of(L" \t\r");
            return from == std::wstring_view::npos ? std::wstring_view() : line.substr(from, to - from + 1);
        }

        /// How many of a mark a line begins with, when it is a fence.
        size_t Fence(std::wstring_view line, wchar_t mark)
        {
            size_t count = 0;
            while (count < line.size() && line[count] == mark) ++count;
            return count >= 3 ? count : 0;
        }
    }

    std::wstring SoFar(std::wstring_view markdown)
    {
        // Where the last paragraph begins, and whether that is in code.
        size_t block = 0, last = 0, fence = 0;
        wchar_t mark = 0;
        for (size_t at = 0; at <= markdown.size();)
        {
            auto end = (std::min)(markdown.find(L'\n', at), markdown.size());
            auto line = Bare(markdown.substr(at, end - at));
            last = at;
            if (fence)
            {
                if (Fence(line, mark) >= fence && line.find_first_not_of(mark) == std::wstring_view::npos) fence = 0, block = end + 1;
            }
            else if (size_t ticks = Fence(line, L'`'), waves = Fence(line, L'~'); ticks || waves)
            {
                fence = ticks ? ticks : waves;
                mark = ticks ? L'`' : L'~';
            }
            else if (line.empty()) block = end + 1;
            at = end + 1;
        }
        std::wstring all(markdown);
        if (fence) return all;
        block = (std::min)(block, all.size());

        auto ending = Bare(markdown.substr(last));
        // The beginning of a fence, or of a line under a heading or a table.
        if (!ending.empty() && (ending.find_first_not_of(L'`') == std::wstring_view::npos || ending.find_first_not_of(L'-') == std::wstring_view::npos ||
                                ending.find_first_not_of(L'=') == std::wstring_view::npos || ending.find_first_not_of(L'#') == std::wstring_view::npos))
        {
            all.resize(last);
            return all;
        }
        // A table is one from its second line, so it waits for that.
        if (auto paragraph = std::wstring_view(all).substr(block); Bare(paragraph).starts_with(L'|'))
        {
            auto first = paragraph.find(L'\n');
            auto second = first == std::wstring_view::npos ? first : paragraph.find(L'\n', first + 1);
            if (second == std::wstring_view::npos)
            {
                all.resize(block);
                return all;
            }
        }

        // The marks within the line that is being written.
        size_t code = 0, link = std::wstring::npos;
        bool strong = false, name = false;
        size_t strongAt = 0;
        for (size_t i = last; i < all.size(); ++i)
        {
            if (all[i] == L'\\' && !code) { ++i; continue; }
            if (all[i] == L'`')
            {
                size_t run = 1;
                while (i + run < all.size() && all[i + run] == L'`') ++run;
                code = !code ? run : code == run ? 0 : code;
                i += run - 1;
            }
            else if (code) continue;
            else if (all[i] == L'*' && i + 1 < all.size() && all[i + 1] == L'*')
            {
                strong = !strong;
                strongAt = i++;
            }
            else if (all[i] == L'[') link = i, name = false;
            else if (all[i] == L']' && link != std::wstring::npos)
            {
                if (i + 1 == all.size() || all[i + 1] != L'(') link = std::wstring::npos;
                else name = true;
            }
            else if (all[i] == L')' && name) link = std::wstring::npos, name = false;
        }
        if (code)
        {
            // Nothing in it yet.
            if (all.back() == L'`') all.resize(all.find_last_not_of(L'`') + 1);
            else all.append(code, L'`');
        }
        else if (name && link != std::wstring::npos)
        {
            // Its name, until the whole address is there.
            auto to = all.find(L"](", link);
            all.resize(to);
            all.erase(link, 1);
            if (strong && strongAt > link) --strongAt;
        }
        if (strong)
        {
            if (strongAt + 2 >= all.size()) all.resize(strongAt);
            else if (all.back() == L'*') all += L'*';
            else
            {
                while (all.back() == L' ') all.pop_back();
                all += L"**";
            }
        }
        return all;
    }

    std::wstring FirstWords(std::wstring_view markdown)
    {
        for (size_t at = 0; at < markdown.size();)
        {
            auto end = (std::min)(markdown.find(L'\n', at), markdown.size());
            auto line = Bare(markdown.substr(at, end - at));
            at = end + 1;
            if (line.empty() || Fence(line, L'`') || Fence(line, L'~') || line.find_first_not_of(L"-=*_| ") == std::wstring_view::npos) continue;
            auto html = MarkdownToHtml(line);
            std::wstring words;
            bool tag = false;
            for (wchar_t c : html)
            {
                if (c == L'<') tag = true;
                else if (c == L'>') tag = false;
                else if (!tag) words += c == L'\n' ? L' ' : c;
            }
            for (auto [name, is] : { std::pair{ L"&lt;", L"<" }, { L"&gt;", L">" }, { L"&quot;", L"\"" }, { L"&#39;", L"'" }, { L"&amp;", L"&" } })
                for (size_t i = 0; (i = words.find(name, i)) != std::wstring::npos; ++i) words.replace(i, wcslen(name), is);
            if (auto said = Bare(words); !said.empty()) return std::wstring(said);
        }
        return {};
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
