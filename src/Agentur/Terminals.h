#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <winrt/Windows.System.h>
#include "Json.h"
#include "Native/PseudoConsole.h"
#include "Store/Store.h"
#include "Terminal/Terminal.h"

namespace Agentur
{
    /// The projects' terminals (DESIGN.md section 8, "Terminals"), in the host,
    /// which owns them as it owns the agents: they go on while the window is
    /// closed. Their shells end with Agentur, but they are kept in the store as
    /// conversations are, with what they have written, and a shell is started
    /// again when one is shown. On the host's main thread; what they write is
    /// handed over to it.
    class Terminals
    {
    public:
        using Jobs = std::function<std::vector<std::shared_ptr<Native::Job>>(Core::Store::ProjectRecord const& project)>;
        /// Does something with the store, and logs what goes wrong.
        using Stored = std::function<void(std::function<void(Core::Store::Store&)> const&)>;
        /// send: a message to the window, when there is one.
        Terminals(winrt::Windows::System::DispatcherQueue const& dispatcher, Jobs jobs, Stored stored, std::function<void(Core::Json::Value const&)> send);
        ~Terminals();

        /// What the projects have now. The shells in one that is gone or hidden
        /// end.
        void Projects(std::vector<Core::Store::ProjectRecord> const& projects, std::set<std::wstring> const& gone);

        /// The window's messages that are about terminals; false when this is
        /// another.
        bool Take(std::wstring const& type, Core::Json::Value const& message);
        /// All of them, for a window just opened.
        void TellAll(std::wstring const& opened = {});
        void NobodyLooks();

        /// A line for each in which something runs besides its shell, for the
        /// question before quitting.
        std::vector<std::wstring> WouldEnd() const;

        /// What the agents' tools have asked for (Terminal::Request). Called
        /// every second while an agent runs.
        void Poll();
        /// That conversation belongs to that terminal from now on (Conversations::New).
        void Tie(std::wstring const& terminal, std::wstring const& conversation);
        /// What the user asked the agent of that terminal, or (with the agent's name) its answer, is
        /// written in the terminal, among the commands.
        void Say(std::wstring const& terminal, std::wstring const& text, std::wstring const& agent = {});
        bool Has(std::wstring const& terminal) { return Find(terminal) != nullptr; }
        bool IsHidden(std::wstring const& terminal) { auto found = Find(terminal); return found && found->Hidden; }
        /// Each terminal that has a conversation, with that.
        std::vector<std::pair<std::wstring, std::wstring>> Tied() const;

        // As with a conversation. Hiding ends a shell in which nothing runs.
        void Rename(std::wstring const& id, std::wstring const& title);
        void Pin(std::wstring const& id, bool on);
        void Hide(std::wstring const& id, bool on);
        /// With all that runs in it and all that it wrote, for good.
        void Delete(std::wstring const& id);

        /// Those with all these words in their names or in what they show, the
        /// latest first: id and the line in which the first word is, marked as
        /// the store marks it.
        struct Hit
        {
            std::wstring Id;
            long long Project{ 0 };
            double Used{ 0 };
            bool Busy{ false };
            /// Empty when they are in its name.
            std::wstring Line;
        };
        std::vector<Hit> Search(std::vector<std::wstring> const& words) const;

    private:
        struct Terminal
        {
            std::wstring Id;
            long long Project{ 0 };
            int Number{ 0 };
            std::wstring Folder;
            /// Without one while its shell has not been started, or has ended.
            std::unique_ptr<Native::PseudoConsole> Console;
            /// Which console it is: what an earlier one still tells is not of this.
            unsigned long long Shell{ 0 };
            /// What was written before this shell, as Screen::Painted has it.
            std::wstring Past;
            /// This console has not written Past (Core::Terminal::Integration): it
            /// stands above what the console has. Always so with a shell that
            /// cannot.
            bool Above{ false };
            /// The shell has been given Past to write, and has not taken it yet.
            bool Handed{ false };
            /// It has taken it, and its prompt is not there yet: the console may have
            /// written Past, all of it or a part.
            bool Taken{ false };
            /// Until it has, the window sees Past and nothing else, since when.
            ULONGLONG Held{ 0 };
            /// What this shell has written.
            Core::Terminal::Kept Kept;
            /// What it shows, as plain text, for the agents' tools.
            Core::Terminal::Screen Screen;
            unsigned long long Logged{ 0 };
            /// The token of the last request of an agent that it took.
            std::wstring Took;
            /// A command an agent has asked for, typed once the shell has
            /// written its first words.
            std::string Command;
            /// What has been said and is not in it yet, and since when.
            std::wstring Said;
            ULONGLONG SaidAt{ 0 };
            /// How much of it the window has.
            unsigned long long Sent{ 0 };
            /// It could not start: what it says instead stays until it is tried again.
            bool Failed{ false };
            /// How it is kept, but for what is above and its title.
            bool Renamed{ false }, Pinned{ false }, Hidden{ false };
            double Created{ 0 }, Used{ 0 };
            /// Where its shell was, and is started again.
            std::wstring At;
            /// Its title is from an earlier shell, until a command gives another.
            bool Before{ false };
            /// Something has been done in it, so that it is worth keeping.
            bool Worked{ false };
            /// The window has told how large it is.
            bool Sized{ false };
            /// How much of what it shows is in the store.
            unsigned long long Saved{ 0 };
            /// Something runs in it besides its shell.
            bool Busy{ false };
            /// The conversation that belongs to it, if one does.
            std::wstring Conversation;
            /// What it is called after (Core::Terminal::TitleOf): the address its
            /// command has told, and which command that is, and what the user
            /// asked its agent last.
            std::wstring Title, Address, Asked;
            unsigned long long AddressOf{ 0 };
            short Columns{ 120 }, Rows{ 30 };
            /// What Tab asked last.
            std::wstring Token;
        };

        Terminal* Find(std::wstring const& id);
        /// A new one. show: the window shows it, as the user has asked for it;
        /// one that an agent opens is only on the left.
        Terminal* Open(long long project, bool show = true);
        /// "Terminal 1", by which the agents know it.
        std::wstring NameOf(Terminal const& terminal) const;
        /// What the user sees: its title, or else that name.
        std::wstring ShownAs(Terminal const& terminal) const;
        /// Its title again; true when it is another.
        /// ended: its shell is ending, so nothing answers at its address.
        bool Entitle(Terminal& terminal, bool ended = false);
        /// terminals.json, when what it says has changed, and the output files.
        void WriteState();
        void WriteLogs(bool now);
        /// Its shell, after what it wrote before.
        void Start(Terminal& terminal);
        /// Its shell ends with all that runs in it. The terminal stays, unless
        /// nothing was done in it.
        void Close(std::wstring const& id);
        /// The same without telling of it; false when it is not worth keeping.
        bool End(Terminal& terminal);
        /// All that it has written, also before this shell, for the store.
        std::wstring Painted(Terminal const& terminal) const;
        /// The user or a command has used it now.
        void Touch(Terminal& terminal);
        Core::Store::TerminalRecord RecordOf(Terminal const& terminal) const;
        /// In the store, with what it has written too.
        void Keep(Terminal& terminal, bool output = false);
        Core::Json::Value Status(Terminal const& terminal) const;
        void SendOutput(Terminal& terminal, bool whole);
        /// For the box under it (Core::Terminal::Integration): runs a command
        /// at its prompt, or types it when the shell has not those keys; asks
        /// what Tab would give; and sends what the shell has said, or its past.
        void Run(Terminal& terminal, std::wstring const& text);
        void Complete(Terminal& terminal, Core::Json::Value const& message);
        void SendCompleted(Terminal const& terminal);
        void SendPast(Terminal const& terminal);
        void PutSaid(Terminal& terminal);
        void Soon();
        /// Which ones run something, once a second.
        void LookAtBusy();

        winrt::Windows::System::DispatcherQueue m_dispatcher{ nullptr };
        winrt::Windows::System::DispatcherQueueTimer m_timer{ nullptr }, m_busyTimer{ nullptr };
        Jobs m_jobs;
        Stored m_stored;
        std::function<void(Core::Json::Value const&)> m_send;
        std::vector<Core::Store::ProjectRecord> m_projects;
        std::vector<std::unique_ptr<Terminal>> m_all;
        /// Those the window shows: on its page, and on the board.
        std::set<std::wstring> m_watched;
        std::string m_stateText;
        unsigned long long m_shells{ 0 };
        ULONGLONG m_loggedAt{ 0 }, m_savedAt{ 0 };
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
    };
}
