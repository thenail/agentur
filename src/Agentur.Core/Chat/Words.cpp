#include "pch.h"
#include "Chat/Words.h"
#include <algorithm>
#include <cwctype>

namespace Agentur::Core::Chat
{
    namespace
    {
        using Json::Value;

        /// Deeper than this, what is left is counted, not shown.
        constexpr int MostLevels = 8;

        bool IsScalar(Value const& value)
        {
            return value.GetKind() != Value::Kind::Object && value.GetKind() != Value::Kind::Array;
        }

        std::wstring Number(double number)
        {
            if (std::abs(number) < 1e15 && number == std::floor(number)) return std::to_wstring(static_cast<long long>(number));
            wchar_t text[64];
            swprintf_s(text, L"%.10g", number);
            return text;
        }

        std::wstring ScalarText(Value const& value, Say const& say, bool complete)
        {
            switch (value.GetKind())
            {
            case Value::Kind::Bool: return say(*value.AsBool() ? L"Yes" : L"No", {});
            case Value::Kind::Number: return Number(*value.AsNumber());
            case Value::Kind::String:
            {
                auto text = *value.AsString();
                return complete ? Visible(text) : WithoutNotes(text);
            }
            default: return say(L"Nothing", {});
            }
        }

        /// A text that is itself JSON, as many MCP tools answer.
        std::optional<Value> Unpack(Value const& value, bool complete)
        {
            auto text = value.AsString();
            if (!text) return std::nullopt;
            // Inside a note's tag too; but not where every tag is to be seen.
            if (!complete) text = WithoutNotes(*text);
            auto first = text->find_first_not_of(L" \t\r\n");
            if (first == std::wstring::npos || ((*text)[first] != L'{' && (*text)[first] != L'[')) return std::nullopt;
            auto inner = Json::Parse(*text);
            if (!inner || IsScalar(*inner)) return std::nullopt;
            return inner;
        }

        /// Words with data after them: "API Error: 400 {...}". Both parts.
        std::optional<std::pair<std::wstring, Value>> Split(Value const& value, bool complete)
        {
            auto text = value.AsString();
            if (!text || complete) return std::nullopt;
            text = WithoutNotes(*text);
            auto last = text->find_last_not_of(L" \t\r\n");
            if (last == std::wstring::npos || ((*text)[last] != L'}' && (*text)[last] != L']')) return std::nullopt;
            for (auto open : { L'{', L'[' })
            {
                auto at = text->find(open);
                if (at == std::wstring::npos || at == 0) continue;
                if (auto inner = Json::Parse(std::wstring_view(*text).substr(at)); inner && (!inner->Items().empty() || !inner->Members().empty()))
                {
                    auto end = text->find_last_not_of(L" \t\r\n", at - 1);
                    return std::pair{ text->substr(0, end == std::wstring::npos ? 0 : end + 1), std::move(*inner) };
                }
            }
            return std::nullopt;
        }

        Value Block(wchar_t const* type)
        {
            auto block = Value::MakeObject();
            block.Set(L"t", type);
            return block;
        }

        Value WriteOutAt(Value const& value, Say const& say, bool complete, int level);

        /// Things that are alike - objects of plain values - as a table.
        std::optional<Value> Table(Value const& list, Say const& say, bool complete)
        {
            if (list.Items().size() < 2) return std::nullopt;
            std::vector<std::wstring> names;
            for (auto const& item : list.Items())
            {
                if (item.GetKind() != Value::Kind::Object) return std::nullopt;
                for (auto const& [name, member] : item.Members())
                {
                    if (!IsScalar(member) || Unpack(member, complete) || Split(member, complete)) return std::nullopt;
                    if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
                }
            }
            if (names.empty() || names.size() > 6) return std::nullopt;

            auto head = Value::MakeArray();
            for (auto const& name : names) head.Append(Humanize(name));
            auto rows = Value::MakeArray();
            for (auto const& item : list.Items())
            {
                auto row = Value::MakeArray();
                for (auto const& name : names)
                {
                    auto member = item.Find(name);
                    row.Append(member ? ScalarText(*member, say, complete) : std::wstring());
                }
                rows.Append(row);
            }
            auto table = Block(L"table");
            table.Set(L"head", head);
            table.Set(L"rows", rows);
            return table;
        }

        Value WriteOutAt(Value const& value, Say const& say, bool complete, int level)
        {
            auto blocks = Value::MakeArray();
            if (auto inner = Unpack(value, complete)) return WriteOutAt(*inner, say, complete, level);

            if (auto parts = Split(value, complete))
            {
                auto text = Block(L"text");
                text.Set(L"text", parts->first);
                blocks.Append(text);
                auto rest = WriteOutAt(parts->second, say, complete, level + 1);
                for (auto const& block : rest.Items()) blocks.Append(block);
                return blocks;
            }

            if (IsScalar(value))
            {
                auto text = Block(L"text");
                text.Set(L"text", ScalarText(value, say, complete));
                blocks.Append(text);
                return blocks;
            }

            bool list = value.GetKind() == Value::Kind::Array;
            int count = static_cast<int>(list ? value.Items().size() : value.Members().size());
            if (count == 0 || level >= MostLevels)
            {
                auto text = Block(L"text");
                text.Set(L"text", count ? say(L"MoreInside", { std::to_wstring(count) }) : say(L"Nothing", {}));
                blocks.Append(text);
                return blocks;
            }

            if (list)
            {
                if (auto table = Table(value, say, complete))
                {
                    blocks.Append(*table);
                    return blocks;
                }
                auto items = Value::MakeArray();
                for (auto const& item : value.Items()) items.Append(WriteOutAt(item, say, complete, level + 1));
                auto block = Block(L"list");
                block.Set(L"items", items);
                blocks.Append(block);
                return blocks;
            }

            auto rows = Value::MakeArray();
            for (auto const& [name, member] : value.Members())
            {
                auto row = Value::MakeObject();
                row.Set(L"name", Humanize(name));
                if (IsScalar(member) && !Unpack(member, complete) && !Split(member, complete)) row.Set(L"text", ScalarText(member, say, complete));
                else row.Set(L"blocks", WriteOutAt(member, say, complete, level + 1));
                rows.Append(row);
            }
            auto fields = Block(L"fields");
            fields.Set(L"rows", rows);
            blocks.Append(fields);
            return blocks;
        }
    }

    std::wstring Humanize(std::wstring_view name)
    {
        if (name.starts_with(L"mcp__"))
        {
            auto rest = name.substr(5);
            auto split = rest.find(L"__");
            if (split == std::wstring_view::npos) return Humanize(rest);
            return Humanize(rest.substr(0, split)) + L" \x00B7 " + Humanize(rest.substr(split + 2));
        }

        std::wstring words;
        for (size_t i = 0; i < name.size(); ++i)
        {
            wchar_t c = name[i];
            if (c == L'_' || c == L'-' || c == L'.' || c == L':' || c == L'/' || iswspace(c))
            {
                if (!words.empty() && words.back() != L' ') words += L' ';
                continue;
            }
            // oldString is two words; URL and MCPTool are not split letter by letter.
            bool upper = iswupper(c) != 0;
            bool afterLower = i > 0 && iswlower(name[i - 1]);
            bool startsWord = i > 0 && iswupper(name[i - 1]) && i + 1 < name.size() && iswlower(name[i + 1]);
            if (upper && (afterLower || startsWord) && !words.empty() && words.back() != L' ') words += L' ';
            bool inCapitals = (i + 1 < name.size() && iswupper(name[i + 1])) || (i > 0 && iswupper(name[i - 1]) && !startsWord);
            words += upper && !inCapitals ? static_cast<wchar_t>(towlower(c)) : c;
        }
        while (!words.empty() && words.back() == L' ') words.pop_back();
        if (!words.empty()) words[0] = static_cast<wchar_t>(towupper(words[0]));
        return words;
    }

    std::wstring OwnWords(std::wstring const& written, std::wstring const& put)
    {
        // The box has line breaks of its own.
        auto plain = [](std::wstring_view text)
        {
            std::wstring out;
            for (size_t i = 0; i < text.size(); ++i)
            {
                if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') continue;
                out += text[i] == L'\r' ? L'\n' : text[i];
            }
            out.erase(out.find_last_not_of(L" \t\n") + 1);
            return out;
        };
        auto all = plain(written), its = plain(put);
        if (its.empty() || !all.ends_with(its)) return written;
        auto own = all.substr(0, all.size() - its.size());
        if (!own.empty() && !own.ends_with(L'\n')) return written;
        return plain(own);
    }

    std::wstring WithoutNotes(std::wstring_view text)
    {
        // These only wrap what is meant to be read.
        constexpr std::wstring_view wrappers[]{ L"tool_use_error", L"local-command-stdout", L"local-command-stderr" };

        std::wstring out;
        size_t at = 0;
        while (at < text.size())
        {
            auto open = text.find(L'<', at);
            if (open == std::wstring_view::npos) break;
            auto end = open + 1;
            while (end < text.size() && (iswalnum(text[end]) || text[end] == L'-' || text[end] == L'_')) ++end;
            auto name = text.substr(open + 1, end - open - 1);
            bool note = !name.empty() && name.find_first_of(L"-_") != std::wstring_view::npos && end < text.size() &&
                        (text[end] == L'>' || text[end] == L' ');
            auto closing = L"</" + std::wstring(name) + L">";
            auto inside = note ? text.find(L'>', end) : std::wstring_view::npos;
            auto close = inside == std::wstring_view::npos ? inside : text.find(closing, inside);
            if (close == std::wstring_view::npos)
            {
                out += text.substr(at, open + 1 - at);
                at = open + 1;
                continue;
            }
            out += text.substr(at, open - at);
            // What was too long for the agent: its beginning, after a line that
            // says so.
            if (name == L"persisted-output")
            {
                auto kept = text.substr(inside + 1, close - inside - 1);
                auto preview = kept.find(L"\nPreview (");
                auto start = preview == std::wstring_view::npos ? preview : kept.find(L'\n', preview + 1);
                if (start != std::wstring_view::npos) out += kept.substr(start + 1);
            }
            if (std::find(std::begin(wrappers), std::end(wrappers), name) != std::end(wrappers))
                out += WithoutNotes(text.substr(inside + 1, close - inside - 1));
            at = close + closing.size();
        }
        if (at < text.size()) out += text.substr(at);
        if (out.size() != text.size())
        {
            // The space a note took goes with it.
            auto last = out.find_last_not_of(L" \t\r\n");
            out.resize(last == std::wstring::npos ? 0 : last + 1);
            auto first = out.find_first_not_of(L" \t\r\n");
            auto line = first == std::wstring::npos ? first : out.rfind(L'\n', first);
            if (line != std::wstring::npos) out.erase(0, line + 1);
        }
        return out;
    }

    std::wstring FileName(std::wstring_view path)
    {
        while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.remove_suffix(1);
        auto slash = path.find_last_of(L"\\/");
        return std::wstring(slash == std::wstring_view::npos ? path : path.substr(slash + 1));
    }

    std::wstring ShortPath(std::wstring_view path, std::wstring_view folder)
    {
        while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) folder.remove_suffix(1);
        auto alike = [](wchar_t a, wchar_t b)
        {
            auto plain = [](wchar_t c) { return c == L'/' ? L'\\' : static_cast<wchar_t>(towlower(c)); };
            return plain(a) == plain(b);
        };
        if (!folder.empty() && path.size() > folder.size() + 1 && (path[folder.size()] == L'\\' || path[folder.size()] == L'/') &&
            std::equal(folder.begin(), folder.end(), path.begin(), alike))
            return std::wstring(path.substr(folder.size() + 1));
        return std::wstring(path);
    }

    std::wstring Bytes(long long size)
    {
        if (size < 1024) return std::to_wstring(size) + L" B";
        double number = static_cast<double>(size) / 1024;
        wchar_t const* unit = L"KB";
        if (number >= 1024)
        {
            number /= 1024;
            unit = L"MB";
        }
        wchar_t text[32];
        swprintf_s(text, number < 10 ? L"%.1f %s" : L"%.0f %s", number, unit);
        return text;
    }

    std::wstring Visible(std::wstring_view text)
    {
        std::wstring out;
        for (wchar_t c : text)
        {
            bool hidden = (c < 0x20 && c != L'\n' && c != L'\r' && c != L'\t') || (c >= 0x7F && c < 0xA0) ||
                          (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2069) ||
                          c == 0xFEFF || c == 0x061C;
            if (!hidden)
            {
                out += c;
                continue;
            }
            wchar_t shown[12];
            swprintf_s(shown, L"[U+%04X]", static_cast<unsigned>(c));
            out += shown;
        }
        return out;
    }

    bool IsData(std::wstring_view text) { return Unpack(Value(std::wstring(text)), false).has_value(); }

    Value WriteOut(Value const& value, Say const& say, bool complete)
    {
        return WriteOutAt(value, say, complete, 0);
    }

    std::wstring Grouped(double number)
    {
        auto plain = std::to_wstring(static_cast<long long>(number));
        wchar_t text[64]{};
        NUMBERFMTW format{};
        wchar_t decimal[4]{}, thousand[4]{};
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, decimal, 4);
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_STHOUSAND, thousand, 4);
        format.Grouping = 3;
        format.lpDecimalSep = decimal;
        format.lpThousandSep = thousand;
        format.NegativeOrder = 1;
        return GetNumberFormatEx(LOCALE_NAME_USER_DEFAULT, 0, plain.c_str(), &format, text, 64) ? text : plain;
    }

    std::wstring TokensText(double number, Say const& say)
    {
        auto whole = static_cast<long long>(number);
        return say(whole == 1 ? L"TokensOne" : L"TokensMany", { Grouped(static_cast<double>(whole)) });
    }

    std::wstring Rounded(double number)
    {
        if (number < 1000) return Grouped(std::floor(number));
        // 999,600 is 1M, not 1000k.
        bool millions = number >= 999'500;
        auto part = number / (millions ? 1'000'000 : 1000);
        auto unit = millions ? L"M" : L"k";
        auto tenths = std::llround(part * 10);
        if (tenths >= 1000 || tenths % 10 == 0) return Grouped(std::round(part)) + unit;
        wchar_t point[8]{ L"." };
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, point, 8);
        return std::to_wstring(tenths / 10) + point + std::to_wstring(tenths % 10) + unit;
    }

    std::wstring TokensRounded(double number, Say const& say)
    {
        return number < 1000 ? TokensText(number, say) : say(L"TokensMany", { Rounded(number) });
    }
}
