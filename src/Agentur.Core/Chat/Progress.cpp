#include "pch.h"
#include "Chat/Progress.h"

namespace Agentur::Core::Chat
{
    Progress ProgressOf(std::vector<Item const*> const& items, double since, Setting const& setting)
    {
        auto const& say = setting.Say;
        Progress progress;
        Item const* now = nullptr;
        int steps = 0;
        if (since > 0)
            for (auto item : items)
                if (!item->Removed && item->Parent.empty() && item->Kind == Kind::User) since = (std::max)(since, item->Started);
        progress.Since = since;
        for (auto item : items)
        {
            if (item->Removed || !item->Parent.empty()) continue;
            if (item->State == State::Running && (item->Kind == Kind::Activity || item->Kind == Kind::Answer)) now = item;
            steps += item->Kind == Kind::Activity && item->Started >= since;
        }
        // Nothing under way is the agent thinking of what to do next.
        if (!now) progress.Line = say(L"Thinking", {});
        else if (now->Kind == Kind::Answer) progress.Line = say(L"WorkWriting", {});
        else if (IsCommand(now->Name)) progress.Line = say(L"ToolRunsCommand", {});
        else if (!ChangedFile(*now).empty()) progress.Line = say(L"ToolChanging", {});
        else progress.Line = Json::TextOf(Describe(*now, setting), L"line");
        if (!progress.Line.empty() && progress.Line.back() != L'\x2026') progress.Line += L"\x2026";

        bool whole = since > 0 && !items.empty() && items.front()->Started <= since + 1000;
        if (whole && steps) progress.Steps = say(steps == 1 ? L"WorkStepsOne" : L"WorkStepsMany", { std::to_wstring(steps) });
        return progress;
    }
}

namespace Agentur::Core::Chat
{
    void Speed::Take(double now, double writing)
    {
        // Less than before: the next reply has begun.
        m_sum += writing >= m_last ? writing - m_last : writing;
        m_last = writing;
        if (!m_seen.empty() && m_seen.back().first >= now) m_seen.back().second = m_sum;
        else m_seen.emplace_back(now, m_sum);
        // The last one before the window is kept: it is what had been written when it began.
        auto first = std::find_if(m_seen.begin(), m_seen.end(), [&](auto const& seen) { return seen.first > now - Window; });
        if (first != m_seen.begin()) m_seen.erase(m_seen.begin(), first - 1);
    }

    double Speed::PerSecond(double now) const
    {
        if (m_seen.empty()) return 0;
        auto from = now - Window;
        auto after = std::find_if(m_seen.begin(), m_seen.end(), [&](auto const& seen) { return seen.first > from; });
        // Begun within the window: from the first that was told.
        if (after == m_seen.begin())
        {
            auto span = now - m_seen.front().first;
            return span >= 1 ? (m_sum - m_seen.front().second) / span : 0;
        }
        return (m_sum - std::prev(after)->second) / Window;
    }
}
