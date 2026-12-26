#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "Chat/Describe.h"
#include "Chat/Item.h"
#include "Usage/Meter.h"

/// What the taskbar panel shows, and which notifications there are (DESIGN.md
/// section 9). The host draws the one and hands Windows the other.
namespace Agentur::Core::Ui
{
    /// An open request in one line.
    struct Asked
    {
        std::wstring Item;
        std::wstring Line;
        /// The line is all there is to it, so that it can be allowed from
        /// there - if all of the line is seen.
        bool Whole{ false };
        bool CanDeny{ false };
        bool operator==(Asked const&) const = default;
    };
    Asked AskedIn(Chat::Item const& request, Chat::Setting const& setting);

    /// A conversation that something goes on in, or that the user has not
    /// looked at since.
    struct Entry
    {
        /// In the panel's order.
        enum class Kind { Waiting, Working, Background, Finished };
        Kind Is{ Kind::Working };
        std::wstring Id, Title, Project;
        std::optional<Ui::Asked> Asks;
        /// What the agent is at.
        std::wstring Doing;
        bool Failed{ false }, Unread{ false };
        /// In the window, and that in front.
        bool Seen{ false };
        /// When the turn began, or was over; in ms since 1970.
        double Since{ 0 };
    };

    /// Those that need the user first; in each group, what has waited
    /// longest first, but what was finished last.
    void Sort(std::vector<Entry>& entries);

    /// The second line of its row.
    std::wstring LineOf(Entry const& entry, double now, Chat::Say const& say, std::wstring const& language);

    /// For the tray icon's tooltip; it has its dot when some need the user.
    std::wstring TipOf(std::vector<Entry> const& entries, Chat::Say const& say);

    /// Something for Windows to show, until it is taken away again.
    struct Notice
    {
        std::wstring Conversation;
        std::wstring Item;
        std::wstring Title, Line, Project;
        bool CanDeny{ false };
        bool operator==(Notice const&) const = default;
    };

    class Notices
    {
    public:
        struct Change
        {
            std::vector<Notice> Show;
            /// The conversations whose notifications are over.
            std::vector<std::wstring> Remove;
        };
        /// What has changed since the last time. A request is told of once,
        /// and never when the user has it before them.
        Change Look(std::vector<Entry> const& entries, bool needsYou, bool done, Chat::Say const& say);

    private:
        std::map<std::wstring, std::wstring> m_known; // the request told of
        std::set<std::wstring> m_up, m_working;
    };

    /// When the PC runs out of memory and a project is the likely reason.
    class MemoryWarning
    {
    public:
        static constexpr double Much = 0.9, Enough = 0.8, Share = 0.25;
        /// used: of the PC's memory, 0 to 1. The project to warn about, once.
        std::optional<long long> Check(double used, std::map<long long, Usage::Use> const& projects, double memoryOfPc);

    private:
        bool m_warned{ false };
    };
}
