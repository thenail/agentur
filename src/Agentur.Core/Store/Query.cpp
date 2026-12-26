#include "pch.h"
#include "Store/Query.h"
#include "Json.h"
#include <algorithm>
#include <cwctype>

namespace Agentur::Core::Store
{
    namespace
    {
        /// "2026-12-24", at the user's own midnight; 0 when it is no date.
        double Date(std::wstring const& text)
        {
            int year = 0, month = 0, day = 0;
            wchar_t rest = 0;
            if (swscanf_s(text.c_str(), L"%4d-%2d-%2d%c", &year, &month, &day, &rest, 1) != 3) return 0;
            SYSTEMTIME local{ static_cast<WORD>(year), static_cast<WORD>(month), 0, static_cast<WORD>(day) }, utc{};
            FILETIME file{};
            if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc) || !SystemTimeToFileTime(&utc, &file)) return 0;
            return static_cast<double>((static_cast<ULONGLONG>(file.dwHighDateTime) << 32 | file.dwLowDateTime) / 10000) - 11644473600000.0;
        }
    }

    Query Query::Parse(std::wstring_view text)
    {
        Query query;
        for (size_t at = 0; at < text.size();)
        {
            if (std::iswspace(text[at]))
            {
                ++at;
                continue;
            }
            // Up to a space, except inside quotes; those are left out.
            std::wstring word, name;
            bool quoted = false;
            for (; at < text.size() && (quoted || !std::iswspace(text[at])); ++at)
            {
                if (text[at] == L'"') quoted = !quoted;
                else if (text[at] == L':' && !quoted && name.empty() && !word.empty()) name = std::exchange(word, {});
                else word += text[at];
            }
            std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
            if (name == L"project") query.Project = word;
            else if (name == L"agent") query.Agent = word;
            else if (name == L"file") { if (!word.empty()) query.Files.push_back(word); }
            else if (name == L"is" && _wcsicmp(word.c_str(), L"waiting") == 0) query.Waiting = true;
            else if (name == L"is" && _wcsicmp(word.c_str(), L"working") == 0) query.Working = true;
            else if (auto date = Date(word); date && (name == L"before" || name == L"after")) (name == L"before" ? query.Before : query.After) = date;
            else
            {
                if (!name.empty()) word = name + L":" + word;
                if (!word.empty()) query.Words.push_back(word);
            }
        }
        return query;
    }

    std::string Query::ForFts(std::vector<std::wstring> const& words)
    {
        std::string all;
        for (auto const& word : words)
        {
            // Signs alone are no words to FTS5, and it would find nothing.
            if (std::none_of(word.begin(), word.end(), [](wchar_t c) { return std::iswalnum(c); })) continue;
            all += (all.empty() ? "\"" : " \"") + Json::ToUtf8(word) + "\"";
        }
        return all.empty() ? all : all + "*";
    }
}
