#include "pch.h"
#include "Chat/HandOver.h"
#include "Lines.h"
#include <algorithm>

namespace Agentur::Core::Chat
{
    namespace
    {
        constexpr size_t MostAsked = 2'000, MostAnswered = 3'000, MostFiles = 40;
        /// With the first one, all that can come into the text.
        constexpr size_t MostTurns = 60;

        std::wstring Tidy(std::wstring_view text, size_t most)
        {
            auto tidy = WithoutNotes(text);
            TrimEnd(tidy);
            if (auto from = tidy.find_first_not_of(L" \t\r\n"); from != std::wstring::npos) tidy.erase(0, from);
            if (tidy.size() <= most) return tidy;
            if (IS_HIGH_SURROGATE(tidy[most - 1])) --most;
            tidy.erase(most);
            // Not in the middle of a word, where words have spaces.
            if (auto space = tidy.find_last_of(L" \n"); space != std::wstring::npos && space > most - 80) tidy.erase(space);
            return tidy + L" \x2026";
        }
    }

    void HandOver::Take(std::vector<Item> const& items)
    {
        for (auto const& item : items)
        {
            if (item.Removed || !item.Parent.empty()) continue;
            if (item.Kind == Kind::User)
            {
                if (auto text = Tidy(item.Text, MostAsked); !text.empty()) m_turns.push_back({ std::move(text), {} });
                if (m_turns.size() > MostTurns) m_turns.erase(m_turns.begin() + 1);
            }
            else if (item.Kind == Kind::Answer && !m_turns.empty())
            {
                if (auto text = Tidy(item.Text, MostAnswered); !text.empty()) m_turns.back().Answered = std::move(text);
            }
            else if (item.Kind == Kind::Activity && item.State == State::Done)
            {
                auto file = ChangedFile(item);
                if (file.empty()) continue;
                // The latest last.
                std::erase_if(m_files, [&](auto const& each) { return _wcsicmp(each.c_str(), file.c_str()) == 0; });
                m_files.push_back(std::move(file));
            }
        }
    }

    std::wstring HandOver::Text(Setting const& setting) const
    {
        if (m_turns.empty()) return {};
        auto const& say = setting.Say;
        auto write = [&](Turn const& turn)
        {
            auto text = say(L"HandOverMe", { turn.Asked });
            if (!turn.Answered.empty()) text += L"\n\n" + say(L"HandOverAgent", { setting.Names.Agent, turn.Answered });
            return text;
        };
        // What it was all about, and then as much of the end as there is room for.
        auto first = write(m_turns.front());
        std::wstring rest;
        auto at = m_turns.size();
        while (at > 1)
        {
            auto one = write(m_turns[at - 1]);
            if (!rest.empty() && first.size() + rest.size() + one.size() > Most) break;
            rest = L"\n\n" + one + rest;
            --at;
        }
        auto text = say(L"HandOverIntro", { setting.Names.Agent }) + L"\n\n" + first;
        if (at > 1) text += L"\n\n\x2026";
        text += rest;
        if (!m_files.empty())
        {
            std::wstring files;
            for (auto i = m_files.size() > MostFiles ? m_files.size() - MostFiles : 0; i < m_files.size(); ++i)
                files += (files.empty() ? L"" : L", ") + ShortPath(m_files[i], setting.Folder);
            text += L"\n\n" + say(L"HandOverFiles", { files });
        }
        // Where the user goes on.
        return text + L"\n\n";
    }
}
