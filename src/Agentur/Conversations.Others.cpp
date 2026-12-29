#include "pch.h"
#include "Conversations.h"
#include <algorithm>
#include <fstream>
#include "Git/View.h"
#include "Others/Others.h"
#include "Times.h"
#include "Trace.h"

// The conversations that work in the same folder at the same time (DESIGN.md
// section 5, "Several in one folder"): which they are and what they have
// changed is written for their agents to read, those at work are told when
// another begins beside them, and what one sends another is passed on.

namespace Agentur
{
    namespace Others = Core::Others;

    namespace
    {
        constexpr ULONGLONG WriteEvery = 2000;

        std::wstring Data() { return Core::AppSettings::DefaultDirectory(); }

        /// As the folder names it, when it is in there.
        std::wstring Within(std::wstring const& path, std::wstring const& folder)
        {
            if (folder.empty() || path.size() <= folder.size() + 1 || _wcsnicmp(path.c_str(), folder.c_str(), folder.size()) != 0) return path;
            auto at = folder.size();
            if (path[at] != L'\\' && path[at] != L'/') return path;
            return path.substr(at + 1);
        }
    }

    std::vector<Others::Working> Conversations::Workers(bool files) const
    {
        std::vector<Others::Working> all;
        for (auto const& each : m_all)
        {
            auto const& conversation = *each;
            bool queued = !conversation.Waits.empty() && !conversation.Held;
            if (conversation.Elsewhere || conversation.Empty() || !(conversation.Busy() || queued)) continue;
            auto const& is = conversation.Is;
            Others::Working one{ is.Id, is.Title, conversation.Who().Short, is.Folder };
            auto const* session = conversation.With.get();
            one.State = session && session->Waiting() ? L"waiting for the user" : session && session->Working() ? L"working" : queued ? L"queued" : L"in the background";
            if (files && session)
            {
                std::vector<Core::Git::Edited> edits;
                Core::Git::TakeEdits(edits, session->Items());
                for (auto const& edit : edits) one.Files.push_back(Within(edit.Path, is.Folder));
            }
            all.push_back(std::move(one));
        }
        return all;
    }

    void Conversations::TellOthers()
    {
        // Which work, and how, is cheap to know; what they have changed is
        // read again now and then.
        auto now = Workers(false);
        std::wstring sign;
        for (auto const& each : now) sign += each.Id + L"|" + each.State + L"|" + each.Title + L"|" + each.Folder + L"|";
        bool due = !now.empty() && GetTickCount64() - m_othersAt >= WriteEvery;
        if (sign != m_othersSign || due || !m_othersTold)
        {
            auto text = Others::Write(Workers(true));
            bool written = text == m_othersText && m_othersTold;
            if (!written)
            {
                auto path = Others::StatePath(Data()), part = path + L".part";
                {
                    std::ofstream file(part, std::ios::binary | std::ios::trunc);
                    file << text;
                    written = file.flush().good();
                }
                // Whole or not at all, for a server reading it meanwhile.
                written = written && MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
            }
            // Tried again the next time when it could not be written.
            if (written)
            {
                m_othersText = text;
                m_othersSign = sign;
                m_othersTold = true;
            }
            m_othersAt = GetTickCount64();
        }

        // Those already at work are told once of each that begins beside
        // them; one that has just started read them in its instructions.
        std::set<std::wstring> working;
        for (auto const& each : now)
            if (each.State == L"working") working.insert(each.Id);
        auto before = std::exchange(m_othersWorking, working);
        for (auto const& one : now)
        {
            if (!working.contains(one.Id) || before.contains(one.Id)) continue;
            for (auto const& other : Others::In(now, one.Folder, one.Id))
            {
                auto beside = Find(other.Id);
                if (!beside || !beside->With || !beside->With->CanGive() || !beside->Introduced.insert(one.Id).second) continue;
                Trace::Log(L"others: " + other.Id + L" told that " + one.Id + L" has begun beside it");
                Give(*beside, Others::Begun(one));
            }
        }
    }

    void Conversations::Introduce(Conversation& conversation)
    {
        conversation.Introduced.clear();
        auto now = Workers(false);
        for (auto const& other : Others::In(now, conversation.Is.Folder, conversation.Is.Id)) conversation.Introduced.insert(other.Id);
    }

    void Conversations::PassOn()
    {
        auto sent = Others::Take(Others::InboxPath(Data()));
        if (sent.empty()) return;
        auto now = Workers(false);
        for (auto const& each : sent)
        {
            auto from = std::find_if(now.begin(), now.end(), [&](auto const& one) { return one.Id == each.From; });
            auto to = from == now.end() ? nullptr : Find(each.To);
            auto beside = from == now.end() ? std::vector<Others::Working>{} : Others::In(now, from->Folder, from->Id);
            // Only between those at work in the same folder, as the server says.
            if (!to || std::none_of(beside.begin(), beside.end(), [&](auto const& one) { return one.Id == each.To; }))
            {
                Trace::Log(L"others: a message from " + each.From + L" to " + each.To + L" was not passed on");
                continue;
            }
            Trace::Log(L"others: a message from " + each.From + L" to " + each.To);
            to->Introduced.insert(each.From);
            Give(*to, Others::Delivered(each, *from));
        }
    }

    void Conversations::Give(Conversation& conversation, std::wstring const& text)
    {
        Core::Agents::Message message(text);
        if (!conversation.Elsewhere && conversation.With && conversation.With->CanGive()) conversation.With->Give(std::move(message));
        else
        {
            // Read when it is its turn again, as what the user said meanwhile.
            message.Id = L"w" + m_run + std::to_wstring(++m_begun);
            if (conversation.Waits.empty()) conversation.Since = Core::Time::Now();
            conversation.Waits.push_back(std::move(message));
            Go();
        }
        KeepWaits(conversation);
        if (conversation.Shown && !conversation.AtEnd) Safely([&] { SendTail(conversation); });
        Tell(conversation);
        Later();
    }
}
