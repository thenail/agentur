#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "Chat/Words.h"
#include "Git/Git.h"
#include "Json.h"

/// What the left side of the window shows, and why (DESIGN.md section 8). The
/// window only draws it.
namespace Agentur::Core::Ui
{
    struct Project
    {
        long long Id{ 0 };
        std::wstring Folder;
        /// 1 and up for the favorites, as the user placed them.
        int Position{ 0 };
        /// No favorite, but shown also when nothing is in it: the user added
        /// it. With 0 it is not.
        static constexpr int Kept = -1;
        bool Closed{ false };
        bool Hidden{ false };
        /// The folder is not there any more.
        bool Gone{ false };
        /// As in the store's ProjectRecord.
        int CpuLimit{ 0 }, MemoryLimit{ 0 };
        bool FullSpeed{ false };
        std::vector<std::wstring> Folders;
        std::wstring Instructions;

        Json::Value ToJson() const;
        static Project FromJson(Json::Value const& value);
    };

    /// A project's Folders, as the host and the window tell them each other.
    Json::Value FoldersToJson(std::vector<std::wstring> const& folders);
    std::vector<std::wstring> FoldersFromJson(Json::Value const* value);

    /// The states of section 5, those that need the user first.
    enum class Showing { Waiting, Working, Queued, Failed, Background, Idle };

    /// The one sign before a title: what matters most of its state and an
    /// unread answer. In that order.
    enum class Sign { Waiting, Working, Queued, Failed, Unread, Background, None };

    struct Row
    {
        /// Line: below the favorites, or what is unread. Place: where the
        /// first favorite is dropped. Heading: over what is unread.
        /// Terminal: one of a project's terminals (Terminal.h), first under it.
        enum class Kind { Project, Conversation, More, MoreProjects, Line, Place, Heading, Terminal };
        Kind Is{ Kind::Conversation };
        /// The conversation's id; the project's number for the others.
        std::wstring Id;
        /// Among what is unread, above the projects. A conversation there is
        /// also in its project.
        bool Unread{ false };
        /// There: which project it is in.
        std::wstring From;
        /// The project it is under; 0 for a project itself, or what is unread.
        long long Under{ 0 };
        std::wstring Title;
        /// What is going on, in words; when it was used for one that is idle.
        std::wstring Second;
        /// How long ago, at the end of the row.
        std::wstring When;
        std::wstring Tip;
        /// Which agent, when the project has conversations with several.
        std::vector<std::wstring> Labels;
        /// A project that takes much of the PC: how much.
        std::wstring Takes;
        /// A project under git: "3 files", when some are not committed.
        std::wstring Files;
        /// With none of those, but commits to push or pull: "Sync 2\x2191",
        /// and the same in words. Syncing: an agent is doing it.
        std::wstring Sync, SyncSaid;
        bool Syncing{ false };
        Showing State{ Showing::Idle };
        /// Of a closed project, what matters most among its conversations.
        Sign Shows{ Sign::None };
        bool Bold{ false };
        bool Pinned{ false };
        /// The new conversation on show, with nothing said in it yet: a row
        /// of its own, first in its project, while it is the one on show.
        bool Blank{ false };
        /// A project above the line.
        bool Favorite{ false };
        /// Project: open. MoreProjects: they are shown.
        bool Open{ false };
        bool Gone{ false };
        /// A closed project: how many need the user.
        int Waiting{ 0 };
        /// What Narrator says.
        std::wstring Spoken;
        bool operator==(Row const&) const = default;
    };

    class MainModel
    {
    public:
        static constexpr int First = 5, More = 20;
        /// A project with nothing newer is under "More projects".
        static constexpr double Recent = 30.0 * 24 * 60 * 60 * 1000;

        /// The conversations as the host tells of them (Conversations::Status).
        void SetConversations(std::vector<Json::Value> const& conversations) { m_conversations = &conversations; }
        /// The terminals as the host tells of them (Terminals::Status).
        void SetTerminals(std::vector<Json::Value> const& terminals) { m_terminals = &terminals; }
        void SetProjects(std::vector<Project> projects) { m_projects = std::move(projects); }

        /// The projects that take much of the PC (Usage::Labels).
        void SetTakes(std::map<long long, std::wstring> takes) { m_takes = std::move(takes); }

        /// How many files are changed and not committed.
        void SetFiles(std::map<long long, int> files) { m_files = std::move(files); }

        /// How far a project's branch is from the one on the server, as of
        /// the last fetch, and whether an agent syncs it now.
        struct Apart
        {
            Git::Status Now;
            bool Syncing{ false };
        };
        void SetApart(std::map<long long, Apart> apart) { m_apart = std::move(apart); }

        /// Shown whatever else is: it is in the chat. One with nothing said in
        /// it yet is "New conversation".
        void Select(std::wstring id)
        {
            m_selected = std::move(id);
            if (m_held != m_selected) m_held.clear();
        }
        /// Opened from what is unread: it stays there until another is on
        /// show, and is not gone from under the pointer.
        void Hold(std::wstring id) { m_held = std::move(id); }
        std::wstring const& Held() const { return m_held; }
        void ShowMore(long long project) { m_more[project] += More; }
        void ToggleOldProjects() { m_old = !m_old; }
        /// A project is being dragged: there has to be somewhere to drop it.
        void SetDragging(bool on) { m_dragging = on; }

        /// The same when the left side is collapsed: then each is an icon.
        std::vector<Row> Rows(double now, Chat::Say const& say, std::wstring const& language) const;

        /// "All projects" (Central.h), which is not in the list but above it:
        /// what matters most among its conversations, as for a closed project.
        Row AllProjects(Chat::Say const& say) const;
        /// Its latest conversation; empty when there is none.
        std::wstring LatestForAll() const;

        /// All of a project's, for the page Chat\list.js: those on the left
        /// side, the latest first, and then those that are hidden. Each can
        /// be hidden or shown, and deleted. The terminals are among them.
        Json::Value List(long long project, double now, Chat::Say const& say) const;

        /// Whether a name comes before another: as in the user's language, so
        /// å, ä and ö are last in Swedish, and 2 is before 10.
        static bool Earlier(std::wstring const& a, std::wstring const& b, wchar_t const* locale = nullptr);

        /// The favorites' ids in the order to keep when a project is put
        /// before another of them, or last with 0.
        std::vector<long long> Moved(long long project, long long before) const;
        /// The same when it is no favorite any longer.
        std::vector<long long> Without(long long project) const;
        /// Up or down by one.
        std::vector<long long> Nudged(long long project, int by) const;
        /// Where a project stands, with its conversations, in the window.
        struct Block
        {
            long long Id{ 0 };
            double Top{ 0 }, Bottom{ 0 };
        };
        /// Where a dragged project lands: among the favorites, before one of
        /// them (0 is last), with the height for the line that says so; or
        /// out of them.
        struct Lands
        {
            bool Out{ false };
            long long Before{ 0 };
            double Line{ 0 };
            bool operator==(Lands const&) const = default;
        };
        /// favorites: where they stand. top: that of the list as it can be
        /// seen; above it is first. end: where their part of the list ends.
        /// Nothing when it would stay where it is.
        static std::optional<Lands> Landing(std::vector<Block> const& favorites, double top, double end, double y, long long dragged);

        static Showing StateOf(Json::Value const& conversation);

        /// "Hide older": those of its project used before it, also those under
        /// "More". Not those pinned, nor those that work or need the user.
        std::vector<std::wstring> Older(std::wstring const& id) const;

    private:
        struct Sorted
        {
            Project const* Project;
            std::vector<Json::Value const*> Conversations;
            double Latest{ 0 };
            bool Old{ false };
        };
        /// The terminals as conversations: each with what is said under it,
        /// which has no row of its own.
        std::vector<Json::Value> Speaking() const;
        /// All that has a row: the conversations and those.
        std::vector<Json::Value const*> Everything(std::vector<Json::Value> const& speaking) const;
        std::vector<Sorted> Sort(std::vector<Json::Value const*> const& all, double now) const;
        std::vector<long long> Favorites() const;
        std::vector<Json::Value const*> ForAll() const;

        std::vector<Json::Value> const* m_conversations{};
        std::vector<Json::Value> const* m_terminals{};
        std::vector<Project> m_projects;
        std::map<long long, int> m_more;
        std::map<long long, std::wstring> m_takes;
        std::map<long long, int> m_files;
        std::map<long long, Apart> m_apart;
        std::wstring m_selected, m_held;
        bool m_old{ false }, m_dragging{ false };
    };
}
