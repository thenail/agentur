#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Agents/Message.h"
#include "Chat/Item.h"
#include "Chat/Permissions.h"
#include "Store/Query.h"
#include "Usage/Tokens.h"

struct sqlite3;

/// What Agentur remembers (DESIGN.md section 7): one SQLite database in WAL
/// mode. Only the host opens it.
///
/// One Store per thread: SQLite connections are not shared.
namespace Agentur::Core::Store
{
    struct StoreError
    {
        std::wstring Message;
    };

    struct ProjectRecord
    {
        long long Id{ 0 };
        std::wstring Folder;
        /// Among the favorites, from 1; -1 for one that the user has added,
        /// and 0 for others.
        int Position{ 0 };
        bool Closed{ false }; // its conversations are folded away on the left
        /// Not on the left side: the user has not added it, or has hidden it.
        bool Hidden{ false };
        /// What its agents together may have of the CPU, in percent, and of
        /// memory, in GB; 0 is no limit.
        int CpuLimit{ 0 }, MemoryLimit{ 0 };
        /// Its agents do not stand back for other programs.
        bool FullSpeed{ false };
        /// More folders its agents may read in, and what they are told
        /// besides the project's own instructions (Instructions.h).
        std::vector<std::wstring> Folders;
        std::wstring Instructions;
        bool operator==(ProjectRecord const&) const = default;
    };

    /// A working copy of a project that Agentur has made (DESIGN.md section
    /// 11). One that was not made here is not in the store, and is never
    /// removed.
    struct WorktreeRecord
    {
        /// Its own, and the one of the project it is a copy of.
        std::wstring Folder, Project;
        std::wstring Branch;
        /// The commit it began from.
        std::wstring Base;
        /// Agentur made the branch for it, so it may take it away again
        /// with the copy; not one that was there before.
        bool Own{ true };
        bool operator==(WorktreeRecord const&) const = default;
    };

    struct ConversationRecord
    {
        std::wstring Id;
        /// Agents::Agent::Id.
        std::wstring Agent{ L"claude" };
        long long Project{ 0 };
        /// Where the agent works; the project's folder, or a copy of it.
        std::wstring Folder;
        /// The agent's own id for it; empty until it has answered.
        std::wstring SessionId;
        std::wstring Title;
        bool Renamed{ false };
        std::wstring Model, Effort, Mode;
        /// Milliseconds since 1970.
        double Created{ 0 }, Used{ 0 };
        bool Pinned{ false }, Hidden{ false };
        bool Unread{ false }, Failed{ false };
        /// It has run in Agentur, so that its items are here.
        bool Ran{ false };
        /// Chat::Context, as JSON.
        std::wstring Context;

        /// The agent's own file for it, with its size when last looked at. For
        /// an agent that is asked for its conversations there is none:
        /// FileTime is when it said that this one was last changed, 0 when it
        /// has it no more, and ReadTo the time that the items here cover.
        std::wstring File;
        long long FileSize{ 0 };
        long long FileTime{ 0 };
        /// What came before the items kept here: the first so many bytes of
        /// a file, which is another conversation's when this is a copy of it.
        std::wstring History;
        long long HistoryTo{ 0 };
        /// How much of File the items kept here cover.
        long long ReadTo{ 0 };
        bool operator==(ConversationRecord const&) const = default;
    };

    /// A project's terminal (DESIGN.md section 8, "Terminals"), which is kept
    /// as a conversation is: its shell ends with Agentur, and it does not.
    struct TerminalRecord
    {
        /// Terminal::IdOf.
        std::wstring Id;
        long long Project{ 0 };
        int Number{ 0 };
        std::wstring Title;
        /// The user has named it, so its title stays.
        bool Renamed{ false };
        /// What the user asked its agent last.
        std::wstring Asked;
        /// Where its shell was.
        std::wstring Folder;
        double Created{ 0 }, Used{ 0 };
        bool Pinned{ false }, Hidden{ false };
        /// The one under it, if something was said there.
        std::wstring Conversation;
        bool operator==(TerminalRecord const&) const = default;
    };

    /// Words that can be searched for.
    struct Words
    {
        /// The item, or "@" and a place in History.
        std::wstring Place;
        double Time{ 0 };
        bool File{ false };
        std::wstring Text;
    };

    struct Match
    {
        std::wstring Conversation;
        std::wstring Place;
        double Time{ 0 };
        /// Around what was found, which stands between \x2 and \x3.
        std::wstring Text;
    };

    struct ItemPage
    {
        std::vector<Chat::Item> Items;
        /// The numbers of the first and the last one; 0 when there are none.
        long long From{ 0 }, To{ 0 };
        /// Whether there are more before and after them.
        bool Before{ false }, After{ false };
    };

    class Store
    {
    public:
        /// Opens or creates it. Throws StoreError.
        explicit Store(std::wstring const& path);
        ~Store();
        Store(Store const&) = delete;
        Store& operator=(Store const&) = delete;

        static std::wstring DefaultPath();

        /// Several changes as one, which is also many times faster.
        void Together(std::function<void()> const& work);

        // ------------------------------------------------------- projects

        std::vector<ProjectRecord> Projects();
        /// The one for a folder, made if there is none, and then hidden until
        /// the user adds it. Upper and lower case are the same.
        ProjectRecord ProjectFor(std::wstring const& folder);
        void Put(ProjectRecord const& project);

        /// Everything said, written and logged, for good. The projects, their
        /// limits and the worktrees stay: they are not conversations.
        void Clear();

        void Put(WorktreeRecord const& worktree);
        void RemoveWorktree(std::wstring const& folder);
        std::vector<WorktreeRecord> Worktrees();

        // ------------------------------------------------------ terminals

        std::vector<TerminalRecord> Terminals();
        /// What it is; what it has written stays as it was.
        void Put(TerminalRecord const& terminal);
        /// What it has written (Terminal::Screen::Painted), for one that is kept.
        void PutOutput(std::wstring const& terminal, std::wstring const& output);
        std::wstring Output(std::wstring const& terminal);
        /// For good, and nothing of it is left in the file.
        void DeleteTerminal(std::wstring const& terminal);

        // -------------------------------------------------- conversations

        std::vector<ConversationRecord> Conversations();
        void Put(ConversationRecord const& conversation);
        /// All that is kept of it, for good, but not the tokens it has used:
        /// its project has used them. It is remembered that it is deleted,
        /// since the agent still has it.
        void Delete(ConversationRecord const& conversation);
        /// Our own ids, with the agent's.
        std::map<std::wstring, std::wstring> Deleted();

        /// Adds an item, or changes it where it is. Of a tool's output only
        /// as much as Chat::MostOutput is kept.
        void PutItem(std::wstring const& conversation, Chat::Item const& item);
        void RemoveItem(std::wstring const& conversation, std::wstring const& id);
        std::optional<Chat::Item> Item(std::wstring const& conversation, std::wstring const& id);
        /// The last count before a number; 0 is the end.
        ItemPage ItemsBefore(std::wstring const& conversation, long long before, int count);
        ItemPage ItemsAfter(std::wstring const& conversation, long long after, int count);
        long long NumberOf(std::wstring const& conversation, std::wstring const& item);

        /// What is written and not sent; empty takes it away. The one without
        /// a conversation is the empty chat's.
        void PutDraft(std::wstring const& conversation, Agents::Message const& draft);
        std::map<std::wstring, Agents::Message> Drafts();

        /// Sent by the user, and waiting for their turn, in their order.
        void PutWaiting(std::wstring const& conversation, std::vector<Agents::Message> const& messages);
        std::map<std::wstring, std::vector<Agents::Message>> Waiting();

        /// The most each model holds, as they have said themselves.
        void PutRoom(std::wstring const& model, double tokens);
        std::map<std::wstring, double> Rooms();

        /// The models and modes that an agent last said it has, as JSON: it
        /// tells of them only once it runs.
        void PutChoices(std::wstring const& agent, std::wstring const& models, std::wstring const& modes);
        std::map<std::wstring, std::pair<std::wstring, std::wstring>> Choices();

        /// What the user was asked for permission to, and answered.
        void Log(std::wstring const& conversation, double time, std::wstring const& tool, std::wstring const& what, std::wstring const& answer);
        /// The latest first, with only the beginning of what is long.
        std::vector<Chat::Answered> Logged(int most);
        std::optional<Chat::Answered> Logged(long long number);

        // --------------------------------------------------------- tokens

        /// How much of one of the agent's files has been counted.
        long long Counted(std::wstring const& file);
        /// A reply that is known already is the same one, wherever it stands.
        void Count(std::wstring const& conversation, std::wstring const& file, long long to, std::vector<Usage::Reply> const& replies);
        /// Read and written in each conversation, or in only one.
        std::map<std::wstring, std::pair<double, double>> Totals(std::wstring const& conversation = {});
        /// Of one conversation; or of a project, by conversation; or of all
        /// projects on the left side, by project. By day, the first one first.
        /// Those of deleted conversations are under Usage::Deleted.
        std::vector<Usage::Tokens> Tokens(std::wstring const& conversation, long long project);

        // --------------------------------------------------------- search

        /// How much of History is in the search.
        long long Indexed(std::wstring const& conversation);
        void Index(std::wstring const& conversation, std::vector<Words> const& words, long long to);
        /// The best places first, no more than one for each conversation. A
        /// question without words gives nothing.
        std::vector<Match> Search(Query const& query, int most);

    private:
        void Migrate();

        sqlite3* m_db{};
        int m_together{ 0 };
    };
}
