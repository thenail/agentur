#pragma once

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <winrt/Windows.System.h>
#include "Agents/Acp/Listing.h"
#include "Agents/Agent.h"
#include "Agents/Claude/Session.h"
#include "Terminals.h"
#include "Json.h"
#include "Library.h"
#include "Native/ChildProcess.h"
#include "Others/Others.h"
#include "Resources.h"
#include "Settings.h"
#include "Store/Store.h"
#include "Ui/Taskbar.h"

namespace Agentur
{
    /// The conversations, those that ran here and those that the agents have
    /// from elsewhere, and their agents' processes, in the host (DESIGN.md
    /// sections 3, 5 and 7). Everything here runs on the host's main thread;
    /// what the processes write and the files hold is handed over to it.
    ///
    /// What came before Agentur took a conversation up is read from the
    /// agent's file when it is looked at; what has come since is in the store.
    /// An agent without files is asked: a process of it lists what it has, and
    /// one takes a conversation up when it is looked at, which tells all of
    /// it. That then is in the store.
    class Conversations
    {
    public:
        /// send: a message to the window, when there is one.
        Conversations(winrt::Windows::System::DispatcherQueue const& dispatcher, Core::AppSettings const& settings,
                      std::function<void(Core::Json::Value const&)> send);
        ~Conversations();

        /// The user added the folder as a project: shown though empty.
        void Keep(std::wstring const& folder);
        /// The project is on the left side from now on.
        void ShowProject(long long id);
        bool IsHidden(long long project) const;

        /// Starts one in the folder, which the user must have trusted. One
        /// that nothing has been said in is taken along instead of another
        /// being made: there is never more than one of those.
        /// terminal: one that belongs to that terminal instead (its page has it
        /// under the terminal), of which there is one empty one at most too.
        void New(std::wstring const& folder, std::wstring const& agent, bool show = true, std::wstring const& terminal = {});
        /// This agent, or when it is not on this PC, one that is.
        std::wstring Preferred(std::wstring const& agent) const;

        /// The window's messages that are about conversations; false when
        /// this is another.
        bool Take(std::wstring const& type, Core::Json::Value const& message);

        /// Everything about all of them, for a window just opened.
        void TellAll();
        /// The window is gone.
        void NobodyLooks();
        void SettingsChanged();

        /// The project that a folder belongs to: its own, or the one that it
        /// is a working copy of.
        std::wstring WholeOf(std::wstring const& folder) const;
        /// Agents may start in the folder.
        std::function<void(std::wstring const& folder)> Trust;

        // For the taskbar (DESIGN.md section 9)
        /// Something of what the next ones tell is different.
        std::function<void()> Changed;
        /// The PC is short of memory, and this project has most of it.
        std::function<void(long long project, std::wstring const& name)> MemoryRunsOut;
        std::vector<Core::Ui::Entry> Entries() const;
        /// Yes, once, or no, to a request that is still open.
        void AnswerRequest(std::wstring const& id, std::wstring const& item, bool allow);
        /// An agent is at work, or a task of its in the background.
        bool AtWork() const;
        /// What would be cut off if the agents ended now: a line for each
        /// conversation.
        std::vector<std::wstring> WouldEnd() const;

    private:
        using Record = Core::Store::ConversationRecord;
        using Session = Core::Agents::Session;
        using Agent = Core::Agents::Agent;
        /// Of an agent with files.
        using Reading = Core::Agents::Claude::Session;
        using Items = std::vector<Core::Chat::Item>;

        struct Conversation
        {
            Record Is;
            std::wstring Problem;
            /// With the agent. None until something is to be sent.
            std::unique_ptr<Session> With;
            /// Follows the agent's file while another program writes it.
            std::unique_ptr<Reading> Reader;
            long long Followed{ 0 };
            std::unique_ptr<Native::ChildProcess> Process;
            /// Counts the processes, so that one's last words are not taken
            /// for the next one's.
            int Generation{ 0 };
            ULONGLONG LastUsed{ 0 };
            /// Items changed since they were stored.
            std::set<std::wstring> Unkept;
            /// Those stored as still running.
            std::set<std::wstring> Unfinished;
            ULONGLONG Kept{ 0 };
            bool WasWorking{ false };
            /// It has had a session since Agentur started: its mode is the one
            /// chosen since, Bypass too, also once an idle process has ended.
            bool Begun{ false };
            ULONGLONG TurnBegan{ 0 };
            /// The same by the clock, in ms since 1970.
            double Since1970{ 0 };
            /// Open in another program now.
            bool Elsewhere{ false };
            /// Asked when its file was last read only to know whether it is
            /// at work there.
            int Peeked{ -1 };
            /// Its process is there only to tell what is in it.
            bool OnlyLooking{ false };
            /// What the process has told is among the items.
            bool Covered{ false };
            std::string Told;

            /// In the window now, in one of its chats.
            bool Shown{ false };
            /// In the window that is in front.
            bool Seen{ false };
            /// The last turn was over while it was not.
            bool Missed{ false };
            /// What the window has of it ends where the conversation does.
            bool AtEnd{ true };
            /// Counts what the window has asked to see of it.
            int Asked{ 0 };
            std::vector<Core::Chat::Command> CommandsTold;

            /// Said, and waiting for the turn to end or for a place among
            /// those at work.
            std::vector<Core::Agents::Message> Waits;
            double Since{ 0 };
            /// They stay until the user says so: the turn was stopped or
            /// failed, or Agentur was closed.
            bool Held{ false };
            /// Those beside it in its folder that its agent knows of, since
            /// its process started.
            std::set<std::wstring> Introduced;
            /// The terminal it belongs to (New), until that is closed. It is
            /// under the terminal and hidden everywhere else.
            std::wstring Terminal;

            /// Nothing has been said in it, and it is nowhere but here.
            bool Empty() const { return Is.Title.empty(); }
            /// Can be reached from the phone, or is about to be.
            bool Remote() const { return With && With->Remote().Is != Core::Agents::Remote::State::Off; }
            bool Busy() const { return With && (With->Working() || With->Waiting() || With->HasWork()); }
            Agent const& Who() const { return Core::Agents::Of(Is.Agent); }
            /// The agent has it no more, and with it all there was.
            bool Lost() const { return !Is.Ran && !Empty() && (Who().HasFiles ? Is.File.empty() : Is.FileTime == 0); }
            /// Where it is read from before what the store has, and how far.
            std::wstring const& HistoryFile() const { return Is.Ran ? Is.History : Is.File; }
        };

        Conversation* Find(std::wstring const& id);
        Conversation* FindSession(std::wstring const& session);
        std::wstring NewId() { return L"c" + std::to_wstring(++m_numbered); }
        /// Where an agent's program is, looked for in the background.
        struct Tool
        {
            std::wstring Path, Version;
            bool Looking{ false };
            /// It has been looked for.
            bool Known{ false };
            /// Not known for an agent that cannot be asked.
            std::optional<bool> SignedIn;
        };
        Tool const& ToolOf(Conversation const& conversation) const { return m_tools.at(conversation.Who().Id); }
        void FindTool(std::wstring const& agent);
        void OnTool(std::wstring const& agent, Tool const& tool);
        /// An empty chat whose agent is not on this PC gets one that is.
        void LeaveMissing();
        /// Being installed from here, and until when it is looked for.
        std::map<std::wstring, ULONGLONG> m_installing;
        winrt::Windows::System::DispatcherQueueTimer m_looks{ nullptr };
        /// Installed from here, and not signed in to yet as far as is known.
        std::set<std::wstring> m_new;
        /// Updates the agents' programs that have not been in the last
        /// hours, in the background (Agent::Update); then looks for them
        /// again, which tells the new version. Conversations already running
        /// go on with the old one.
        void UpdateTools();
        /// When each was last updated, by GetTickCount64; there while it is.
        std::map<std::wstring, ULONGLONG> m_updated;
        std::set<std::wstring> m_updating;
        void TellAgents();
        /// How much of the plans is used; asks the programs now and then.
        void LookAtPlans();
        /// Whose plan it is and what the limits went to. Only when the user
        /// looks at it: the agent's program reads all conversations for it.
        void LookAtReport(std::wstring const& agent);
        void TellReport(std::wstring const& agent);
        /// Starts an agent's program beside the conversations and asks it
        /// something. Both are called on a thread of their own: take with all
        /// that was heard and it has not taken off, until it is true, and then over.
        void AskAside(std::wstring const& agent, std::vector<std::string> lines, int seconds, std::function<bool(std::string&)> take, std::function<void()> over);
        /// The same with other arguments, in a folder (none: a folder of no
        /// project). take may give a line to write a second later.
        void AskIn(std::wstring const& agent, std::vector<std::wstring> arguments, std::wstring folder, std::vector<std::string> lines, int seconds,
                   std::function<bool(std::string& heard, std::string& again)> take, std::function<void()> over);
        /// The MCP servers that each agent has in a project (DESIGN.md section
        /// 8, "MCP servers"), asked for when the user looks at them.
        void LookAtServers(long long project);
        /// Turns one on or off there, in the folder as Agentur writes it and
        /// then with its drive letter written the other way, since the agent
        /// may keep the two apart. Asks for them all again with it.
        void SwitchServer(long long project, std::wstring const& agent, std::wstring const& server, bool on);
        /// other: the folder written the other way, to make the change there
        /// too once it is made, never at the same time.
        void AskServers(long long project, std::wstring const& agent, std::wstring const& server, bool on, std::wstring const& other = {});
        void TellServers(long long project, std::wstring const& agent);
        /// The change that waits longest, if no other is being made.
        void NextSwitch();
        void OnLimits(std::wstring const& agent, std::vector<Core::Usage::Limit> const& limits, bool all = false);
        /// Whose key its use is paid with: "own", the one given to Agentur;
        /// "windows", one in the environment; or empty.
        std::wstring KeyOf(Agent const& agent) const;
        void SetUp(std::wstring const& agent, std::wstring const& what);

        /// An agent being asked which conversations it has.
        struct Asked
        {
            std::unique_ptr<Core::Agents::Acp::Listing> List;
            std::unique_ptr<Native::ChildProcess> Process;
            ULONGLONG Began{ 0 };
            int Generation{ 0 };
        };
        /// Not more often than now and then, unless something has happened.
        void AskForLists(bool now = false);
        void OnListed(Agent const& agent, Core::Agents::Acp::Listing const& list);
        /// Has the agent tell what is in the one on show, when there may be
        /// something that is not here.
        void LookInto(Conversation& conversation);
        /// All there is of it is here, as of now.
        static void Cover(Conversation& conversation);
        long long ProjectFor(std::wstring const& folder, bool& made);

        // Whose turn it is
        void Say(Conversation& conversation, Core::Agents::Message message);
        /// Sends what waits, to those that may begin now.
        void Go();
        void Deliver(Conversation& conversation);
        void KeepWaits(Conversation& conversation);
        int Working() const;
        static bool IsWorking(Conversation const& each) { return each.With && each.With->Working() && !each.With->Waiting(); }
        /// Those of its files that are Agentur's own copies.
        static void Forget(Core::Agents::Message const& message);

        /// Ready to go on with: what others have written in it is taken in.
        void Begin(Conversation& conversation);
        void EnsureProcess(Conversation& conversation);
        void EndProcess(Conversation& conversation);
        void OnLine(std::wstring const& id, int generation, std::string const& line);
        void OnClosed(std::wstring const& id, int generation);

        // Git (Conversations.Git.cpp)
        using Copy = Core::Store::WorktreeRecord;
        Copy const* CopyOf(std::wstring const& folder) const;
        void OnCopies(std::function<void()> work);
        void Back(std::function<void()> work);
        void TellCopy(wchar_t const* what, std::wstring const& id, std::wstring const& problem, std::function<void(Core::Json::Value&)> const& more = {});
        /// branch: one that is there to begin on, empty for a new one.
        void MakeCopy(std::wstring const& project, std::wstring const& name, std::wstring const& branch = {}, bool remote = false);
        void LookAtCopy(Conversation const& conversation);
        void RemoveCopy(Conversation const& conversation, bool branch, std::wstring const& seen);
        /// Takes away those that were made and never used.
        void ForsakeCopies();
        void TellEdits(Conversation& conversation, std::wstring const& path);
        /// Git work in the Changes view (DESIGN.md section 11): an agent that
        /// keeps no conversation does it, and what it says goes to the window.
        /// leave: files a commit is not to have.
        void DoChore(std::wstring const& folder, std::wstring const& what, std::wstring const& language, std::vector<std::wstring> const& leave);
        /// The folders that one runs in.
        std::set<std::wstring> m_chores;
        /// All of a conversation, some items at a time, on the reader's own
        /// thread, and then done on this one.
        void ReadThrough(Conversation& conversation, std::function<void(std::vector<Core::Chat::Item> const&)> take, std::function<void()> done);
        void TellHandOver(Conversation& conversation, std::wstring const& agent);
        void TellPermissions(Core::Json::Value const& message);
        void TellTokens(Core::Json::Value const& message);
        void OnCommitted(Core::Json::Value const& message);

        // Those in the same folder (Conversations.Others.cpp)
        /// Those at work, and with files what each has changed.
        std::vector<Core::Others::Working> Workers(bool files) const;
        /// Writes which work, when it has changed, and tells those at work
        /// of the ones that began beside them.
        void TellOthers();
        /// Its process starts, and its agent reads who is beside it.
        void Introduce(Conversation& conversation);
        /// What one has sent another.
        void PassOn();
        /// To the turn that is running, or the next one.
        void Give(Conversation& conversation, std::wstring const& text);
        std::wstring m_othersSign;
        std::string m_othersText;
        ULONGLONG m_othersAt{ 0 };
        bool m_othersTold{ false };
        /// Those whose turn was running when last looked.
        std::set<std::wstring> m_othersWorking;

        // What the window is told
        Core::Json::Value Status(Conversation const& conversation) const;
        void Tell(Conversation& conversation, bool show = false);
        void TellProjects();
        std::wstring ProjectName(Record const& record) const;
        void Show(std::wstring const& id, std::wstring const& at);
        void OnShow(std::set<std::wstring> const& ids);
        void TellCommands(Conversation& conversation);
        void SendTail(Conversation& conversation);
        void SendAround(Conversation& conversation, std::wstring const& place);
        void SendOlder(Conversation& conversation, std::wstring const& before);
        void SendNewer(Conversation& conversation, std::wstring const& after);
        void SendSteps(Conversation& conversation, std::wstring const& call);
        void SendItems(Conversation const& conversation, wchar_t const* how, Items const& items,
                       std::initializer_list<std::pair<wchar_t const*, std::wstring>> more = {});
        /// Reads a part of a file on the other thread, and then, if the same
        /// conversation is still on show, does the rest here.
        void ReadPage(Conversation const& conversation, std::function<Core::Agents::Claude::Transcript::Page()> read,
                      std::function<void(Conversation&, Core::Agents::Claude::Transcript::Page&)> then);
        /// Those cut off when a page or a process ended.
        static void Settle(Items& items, Core::Chat::State state);
        /// Where the items before the stored ones are.
        static std::wstring BeforeStored(Conversation const& conversation);
        void Search(Core::Json::Value const& message);
        void Fork(Conversation& conversation);
        /// Takes it out of m_all.
        void Delete(Conversation& conversation);

        // What is kept
        void Keep(Conversation& conversation);
        void KeepItems(Conversation& conversation, bool all);
        /// What another program has added to its file.
        void Follow(Conversation& conversation);
        /// Whether one open in another program is at work, when no chat shows it.
        void Peek(Conversation& conversation);
        void Safely(std::function<void()> const& work);

        void OnLooked(Library::Seen const& seen);
        void OnRunning(std::map<std::wstring, unsigned long> const& running);
        void IndexAll();
        /// Has the tokens counted of one whose agent has no files, when it
        /// may have more than was counted.
        void CountReplies(Conversation const& conversation);

        void Later();
        void Flush();
        void LookAround();

        winrt::Windows::System::DispatcherQueue m_dispatcher{ nullptr };
        winrt::Windows::System::DispatcherQueueTimer m_flush{ nullptr };
        winrt::Windows::System::DispatcherQueueTimer m_rounds{ nullptr };
        winrt::Windows::System::DispatcherQueueTimer m_updates{ nullptr };
        Core::AppSettings const& m_settings;
        /// Settings.Models as they were when last looked at.
        std::map<std::wstring, Core::AppSettings::ModelChoice> m_chosenModels;
        /// Settings.Modes, likewise.
        std::map<std::wstring, Core::AppSettings::ModeChoice> m_chosenModes;
        std::unique_ptr<Resources> m_resources;
        /// After the resources, whose jobs they are in.
        std::unique_ptr<Terminals> m_terminals;
        /// Those whose terminal is closed belong to none: another may get its id.
        void LeaveClosedTerminals();
        std::function<void(Core::Json::Value const&)> m_send;
        std::unique_ptr<Core::Store::Store> m_store;
        std::vector<std::unique_ptr<Conversation>> m_all;
        std::vector<Core::Store::ProjectRecord> m_projects;
        std::vector<Copy> m_copies;
        std::set<std::wstring> m_gone;
        std::map<std::wstring, unsigned long> m_running;
        /// The agents' own ids of those the user has deleted here.
        std::set<std::wstring> m_deleted;
        std::map<std::wstring, double> m_rooms;
        /// As one of the agent's last said, for those that have not started.
        std::map<std::wstring, Core::Json::Value> m_models;
        std::map<std::wstring, Core::Json::Value> m_modes;
        /// The size of each file when its tokens were last sent to be counted.
        std::map<std::wstring, long long> m_counted;
        /// Tokens read and written in each.
        std::map<std::wstring, std::pair<double, double>> m_totals;
        std::map<std::wstring, std::vector<Core::Chat::Command>> m_commands;
        int m_numbered{ 0 };
        /// In the ids of items, so that no two times of running have the same.
        std::wstring m_run;
        int m_begun{ 0 };

        std::map<std::wstring, Tool> m_tools; // by agent
        std::map<std::wstring, Core::Usage::Plan> m_plans;
        std::map<std::wstring, double> m_planAsked;
        /// A window has asked for them.
        bool m_plansWanted{ false };
        struct Reported
        {
            double At{ 0 };
            bool Asking{ false };
            Core::Usage::Report Is;
        };
        /// Only here, never kept: it is personal.
        std::map<std::wstring, Reported> m_reports;
        struct Listed
        {
            std::vector<Core::Agents::Server> All;
            /// They have been told of.
            bool Told{ false };
            bool Asking{ false };
            /// A server is being turned on or off.
            bool Switching{ false };
            /// The last change was not made, and why, in the agent's words.
            bool Refused{ false };
            std::wstring Why;
            double At{ 0 };
            /// What is heard for an older question is not taken.
            int Generation{ 0 };
        };
        /// By project and agent.
        std::map<std::pair<long long, std::wstring>, Listed> m_servers;
        /// Changes to them, made one at a time.
        std::deque<std::function<void()>> m_switches;
        bool m_switching{ false };
        std::map<std::wstring, Asked> m_lists;
        /// There is a window, or was.
        bool m_wantsLists{ false };
        /// A recording to play instead (--fake-agent, tests\fake-agent).
        std::wstring m_recording;
        /// Gone with this object: what is still queued for it checks first.
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
        std::unique_ptr<Worker> m_reader, m_copier;
        std::unique_ptr<Library> m_library;
    };
}
