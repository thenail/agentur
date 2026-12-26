#include "pch.h"
#include "Chat/Mentions.h"

namespace Agentur::Core::Chat
{
    namespace
    {
        bool IsSpace(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; }

        std::wstring Lower(std::wstring_view text)
        {
            std::wstring lower(text);
            if (!lower.empty()) CharLowerBuffW(lower.data(), static_cast<DWORD>(lower.size()));
            std::replace(lower.begin(), lower.end(), L'\\', L'/');
            return lower;
        }

        bool InOrder(std::wstring_view text, std::wstring_view letters)
        {
            size_t at = 0;
            for (auto c : text)
                if (at < letters.size() && c == letters[at]) ++at;
            return at == letters.size();
        }
    }

    Writing WritingAt(std::wstring_view text, size_t caret)
    {
        caret = (std::min)(caret, text.size());
        auto from = caret;
        while (from > 0 && !IsSpace(text[from - 1])) --from;
        auto word = text.substr(from, caret - from);
        if (word.empty()) return {};
        if (word[0] == L'/' && from == 0 && word.find(L'/', 1) == std::wstring_view::npos)
            return { Writing::Kind::Command, from, caret, std::wstring(word.substr(1)) };
        if (word[0] == L'@' && word.find(L'"') == std::wstring_view::npos) return { Writing::Kind::File, from, caret, std::wstring(word.substr(1)) };
        return {};
    }

    std::vector<Command> FindCommands(std::vector<Command> const& all, std::wstring_view query, size_t most)
    {
        auto wanted = Lower(query);
        std::vector<Command> found;
        for (int rank = 0; rank < 2; ++rank)
            for (auto const& each : all)
            {
                auto at = Lower(each.Name).find(wanted);
                if (at == std::wstring::npos || (at == 0) != (rank == 0) || found.size() >= most) continue;
                found.push_back(each);
            }
        return found;
    }

    std::vector<std::wstring> FindFiles(std::vector<std::wstring> const& files, std::wstring_view query, size_t most)
    {
        auto wanted = Lower(query);
        struct Match
        {
            int Rank;
            std::wstring const* Path;
        };
        std::vector<Match> matches;
        for (auto const& path : files)
        {
            auto lower = Lower(path);
            auto name = std::wstring_view(lower).substr(lower.find_last_of(L'/') + 1);
            auto at = name.find(wanted);
            int rank = at == 0 ? 0 : at != std::wstring_view::npos ? 1 : lower.find(wanted) != std::wstring::npos ? 2 : InOrder(name, wanted) ? 3 : InOrder(lower, wanted) ? 4 : -1;
            if (rank >= 0) matches.push_back({ rank, &path });
        }
        auto better = [](Match const& a, Match const& b)
        {
            if (a.Rank != b.Rank) return a.Rank < b.Rank;
            if (a.Path->size() != b.Path->size()) return a.Path->size() < b.Path->size();
            return *a.Path < *b.Path;
        };
        auto kept = matches.begin() + static_cast<ptrdiff_t>((std::min)(most, matches.size()));
        std::partial_sort(matches.begin(), kept, matches.end(), better);
        std::vector<std::wstring> found;
        for (auto each = matches.begin(); each != kept; ++each) found.push_back(*each->Path);
        return found;
    }

    Written Choose(std::wstring_view text, Writing const& at, std::wstring_view chosen)
    {
        std::wstring put(at.Is == Writing::Kind::Command ? L"/" : L"@");
        bool quoted = at.Is == Writing::Kind::File && std::any_of(chosen.begin(), chosen.end(), IsSpace);
        if (quoted) put += L'"';
        put += chosen;
        if (quoted) put += L'"';
        auto rest = text.substr((std::min)(at.To, text.size()));
        if (rest.empty() || !IsSpace(rest[0])) put += L' ';
        Written written{ std::wstring(text.substr(0, at.From)) + put };
        written.Caret = written.Text.size() + (put.back() == L' ' ? 0 : 1);
        written.Text += rest;
        return written;
    }
}
