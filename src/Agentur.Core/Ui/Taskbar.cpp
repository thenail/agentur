#include "pch.h"
#include "Ui/Taskbar.h"
#include "Times.h"
#include <algorithm>

namespace Agentur::Core::Ui
{
    using Json::IsSet;
    using Json::TextOf;

    namespace
    {
        /// Longer ones are read in the chat.
        constexpr size_t LongestCommand = 160;

        std::wstring OneLine(std::wstring text)
        {
            auto from = text.find_first_not_of(L" \t\r\n");
            if (from == std::wstring::npos) return {};
            text.erase(0, from);
            text.resize((std::min)(text.size(), text.find_first_of(L"\r\n")));
            return text;
        }
    }

    Asked AskedIn(Chat::Item const& request, Chat::Setting const& setting)
    {
        Asked asked;
        asked.Item = request.Id;
        auto view = Chat::Describe(request, setting);
        asked.Line = OneLine(TextOf(view, L"title"));
        // The others are answered with more than a yes or no.
        if (TextOf(view, L"card") == L"question")
        {
            if (auto questions = request.Input.Find(L"questions"); questions && !questions->Items().empty())
                if (auto first = OneLine(TextOf(questions->Items().front(), L"question")); !first.empty()) asked.Line = first;
            return asked;
        }
        if (TextOf(view, L"card") != L"permission") return asked;
        asked.CanDeny = true;
        auto command = TextOf(request.Input, L"command");
        if (!Chat::IsCommand(request.Name) || command.empty()) return asked;
        asked.Line = setting.Say(L"PanelRun", { OneLine(Chat::Visible(command)) });
        bool more = std::any_of(request.Input.Members().begin(), request.Input.Members().end(),
                                [](auto const& each) { return each.first != L"command" && each.first != L"description"; });
        asked.Whole = !more && command.size() <= LongestCommand && OneLine(Chat::Visible(command)) == command &&
                      !IsSet(request.Details, L"requires_user_interaction") && TextOf(request.Details, L"blocked_path").empty();
        return asked;
    }

    void Sort(std::vector<Entry>& entries)
    {
        std::stable_sort(entries.begin(), entries.end(), [](Entry const& a, Entry const& b)
        {
            if (a.Is != b.Is) return a.Is < b.Is;
            return a.Is == Entry::Kind::Finished ? a.Since > b.Since : a.Since < b.Since;
        });
    }

    std::wstring LineOf(Entry const& entry, double now, Chat::Say const& say, std::wstring const& language)
    {
        switch (entry.Is)
        {
        case Entry::Kind::Waiting: return entry.Asks && !entry.Asks->Line.empty() ? entry.Asks->Line : say(L"StateWaiting", {});
        case Entry::Kind::Working:
        {
            auto line = entry.Doing.empty() ? say(L"StateWorking", {}) : entry.Doing;
            auto minutes = entry.Since > 0 ? static_cast<int>((now - entry.Since) / 60'000) : 0;
            return minutes > 0 ? line + L" \x00B7 " + say(L"PanelMinutes", { std::to_wstring(minutes) }) : line;
        }
        case Entry::Kind::Background: return say(L"StateBackground", {});
        case Entry::Kind::Finished: return say(entry.Failed ? L"PanelFailed" : L"PanelDone", { Time::Ago(entry.Since, now, say, language) });
        }
        return {};
    }

    std::wstring TipOf(std::vector<Entry> const& entries, Chat::Say const& say)
    {
        auto count = [&](Entry::Kind kind) { return std::count_if(entries.begin(), entries.end(), [&](auto const& each) { return each.Is == kind; }); };
        std::wstring tip = L"Agentur";
        if (auto waiting = count(Entry::Kind::Waiting)) tip += L"\n" + say(L"TipWaiting", { std::to_wstring(waiting) });
        if (auto working = count(Entry::Kind::Working)) tip += L"\n" + say(L"TipWorking", { std::to_wstring(working) });
        return tip;
    }

    Notices::Change Notices::Look(std::vector<Entry> const& entries, bool needsYou, bool done, Chat::Say const& say)
    {
        Change change;
        std::set<std::wstring> there, working;
        for (auto const& entry : entries)
        {
            there.insert(entry.Id);
            bool busy = entry.Is == Entry::Kind::Waiting || entry.Is == Entry::Kind::Working;
            if (busy) working.insert(entry.Id);

            auto known = m_known.find(entry.Id);
            auto asks = entry.Is == Entry::Kind::Waiting && entry.Asks ? entry.Asks->Item : std::wstring();
            bool fresh = !asks.empty() && (known == m_known.end() || known->second != asks);
            bool answered = asks.empty() && known != m_known.end();
            if (asks.empty()) m_known.erase(entry.Id);
            else m_known[entry.Id] = asks;

            bool finished = !busy && entry.Unread && m_working.contains(entry.Id);
            bool over = entry.Seen || (busy && !entry.Unread && asks.empty()) || answered;
            if (over && m_up.erase(entry.Id)) change.Remove.push_back(entry.Id);
            if (entry.Seen) continue;
            if (fresh && needsYou) change.Show.push_back({ entry.Id, asks, entry.Title, entry.Asks->Line, entry.Project, entry.Asks->CanDeny });
            else if (finished && done) change.Show.push_back({ entry.Id, {}, entry.Title, say(entry.Failed ? L"StateFailed" : L"ToastDone", {}), entry.Project, false });
            else
            {
                // Another request than the one it tells of.
                if (fresh && m_up.erase(entry.Id)) change.Remove.push_back(entry.Id);
                continue;
            }
            m_up.insert(entry.Id);
        }
        for (auto up = m_up.begin(); up != m_up.end();)
            if (there.contains(*up)) ++up;
            else
            {
                change.Remove.push_back(*up);
                up = m_up.erase(up);
            }
        std::erase_if(m_known, [&](auto const& each) { return !there.contains(each.first); });
        m_working = std::move(working);
        return change;
    }

    std::optional<long long> MemoryWarning::Check(double used, std::map<long long, Usage::Use> const& projects, double memoryOfPc)
    {
        if (used < Enough) m_warned = false;
        if (used <= Much || m_warned || memoryOfPc <= 0) return std::nullopt;
        auto most = std::max_element(projects.begin(), projects.end(), [](auto const& a, auto const& b) { return a.second.Memory < b.second.Memory; });
        if (most == projects.end() || most->second.Memory <= memoryOfPc * Share) return std::nullopt;
        m_warned = true;
        return most->first;
    }
}
