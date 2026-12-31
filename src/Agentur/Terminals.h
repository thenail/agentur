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
    /// closed, and end with Agentur. On the host's main thread; what they
    /// write is handed over to it.
    class Terminals
    {
    public:
        using Jobs = std::function<std::vector<std::shared_ptr<Native::Job>>(Core::Store::ProjectRecord const& project)>;
        /// send: a message to the window, when there is one.
        Terminals(winrt::Windows::System::DispatcherQueue const& dispatcher, Jobs jobs, std::function<void(Core::Json::Value const&)> send);
        ~Terminals();

        /// What the projects have now. The terminals of one that is gone or
        /// hidden end.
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
        /// What the user asked the agent of that terminal, or its answer, is
        /// written in the terminal, among the commands.
        void Say(std::wstring const& terminal, std::wstring const& text, bool user);
        bool Has(std::wstring const& terminal) { return Find(terminal) != nullptr; }

    private:
        struct Terminal
        {
            std::wstring Id;
            long long Project{ 0 };
            int Number{ 0 };
            std::wstring Folder;
            std::unique_ptr<Native::PseudoConsole> Console;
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
            /// It could not start: what it says instead stays until it is closed.
            bool Failed{ false };
            /// Something runs in it besides its shell.
            bool Busy{ false };
            /// The conversation that belongs to it, if one does.
            std::wstring Conversation;
            short Columns{ 120 }, Rows{ 30 };
            /// What Tab asked last.
            std::wstring Token;
        };

        Terminal* Find(std::wstring const& id);
        /// show: the window shows it, as the user has asked for it; one that an
        /// agent opens is only on the left.
        Terminal* Open(long long project, bool show = true);
        std::wstring NameOf(Terminal const& terminal) const;
        /// terminals.json, when what it says has changed, and the output files.
        void WriteState();
        void WriteLogs(bool now);
        void Close(std::wstring const& id);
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
        std::function<void(Core::Json::Value const&)> m_send;
        std::vector<Core::Store::ProjectRecord> m_projects;
        std::vector<std::unique_ptr<Terminal>> m_all;
        /// The one the window shows.
        std::wstring m_watched;
        std::string m_stateText;
        ULONGLONG m_loggedAt{ 0 };
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
    };
}
