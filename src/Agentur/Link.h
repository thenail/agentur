#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include "Json.h"
#include "Settings.h"

/// The line between the host and the UI process (DESIGN.md section 3), as in
/// Kabelpost. The host is plain Win32 and stays; the window is WinUI, which
/// cannot be unloaded once in a process, so it has a process of its own
/// (Agentur.exe --ui) that exits when it is closed.
///
/// Messages are JSON objects with a "type", passed as WM_COPYDATA between two
/// message-only windows. Receiving one only queues it; it is handled once the
/// message loop is back at the top, so neither side is re-entered halfway.
namespace Agentur::Link
{
    /// One with data of its own (AGENTUR_DATA), for a test, runs beside the
    /// user's, and neither finds the other.
    inline std::wstring HostClass() { return Core::DataOverride().empty() ? L"Agentur.Host" : L"Agentur.Host.Test"; }
    inline constexpr wchar_t UiClass[] = L"Agentur.Ui";

    namespace Type
    {
        // UI -> host
        inline constexpr wchar_t Hello[] = L"hello";               // { hwnd }
        inline constexpr wchar_t SaveSettings[] = L"saveSettings"; // { settings }
        inline constexpr wchar_t TrustFolder[] = L"trustFolder";         // { folder }
        inline constexpr wchar_t NewConversation[] = L"newConversation"; // { folder?, agent?, keep?, quietly? }: those not given are the last used. keep: the project stays on the left side though nothing is in it
        // { id, at? }: answered with the last of its items, or those around a place that a search gave
        inline constexpr wchar_t Show[] = L"show";
        inline constexpr wchar_t OnShow[] = L"onShow";                   // { ids }: all of them, whenever it changes
        inline constexpr wchar_t Typing[] = L"typing";                   // { id }: something is about to be said in it
        inline constexpr wchar_t Older[] = L"older";                     // { id, before } - as the items came with
        inline constexpr wchar_t Newer[] = L"newer";                     // { id, after }
        // { id, item }: what a sub-agent did, when it is not in the conversation; answered with items, with under: the same item
        inline constexpr wchar_t Steps[] = L"steps";
        inline constexpr wchar_t Rename[] = L"rename";                   // { id, title }
        inline constexpr wchar_t Pin[] = L"pin";                         // { id, on }
        inline constexpr wchar_t Read[] = L"read";                       // { id }
        inline constexpr wchar_t Hide[] = L"hide";                       // { id, on }
        inline constexpr wchar_t Delete[] = L"delete";                   // { id }: what Agentur keeps of it
        inline constexpr wchar_t Copy[] = L"copy";                       // { id } - goes on in a copy of it
        inline constexpr wchar_t Terminal[] = L"terminal";               // { id }
        inline constexpr wchar_t Draft[] = L"draft";                     // { id, text, files? } - Agents::Message
        inline constexpr wchar_t OrderProjects[] = L"orderProjects";     // { projects }: the favorites, in order
        inline constexpr wchar_t CloseProject[] = L"closeProject";       // { project, on }
        inline constexpr wchar_t HideProject[] = L"hideProject";         // { project }
        inline constexpr wchar_t Search[] = L"search";                   // { text, number }
        inline constexpr wchar_t Say[] = L"say";                         // { id, text, files? }: at once, or when it is its turn
        inline constexpr wchar_t SendWaiting[] = L"sendWaiting";         // { id, message }: one that is held, or into the turn that is running
        inline constexpr wchar_t TakeBack[] = L"takeBack";               // { id, message, keep? }: keep: its files are still in use
        inline constexpr wchar_t Stop[] = L"stop";                       // { id }
        inline constexpr wchar_t Answer[] = L"answer";                   // { id, item, answer }
        inline constexpr wchar_t StopTask[] = L"stopTask";               // { id, item }
        inline constexpr wchar_t SetModel[] = L"setModel";               // { id, model }
        inline constexpr wchar_t SetEffort[] = L"setEffort";             // { id, effort }
        inline constexpr wchar_t SetMode[] = L"setMode";                 // { id, mode }: what it asks about, Agents::Mode
        inline constexpr wchar_t EndAgent[] = L"endAgent";               // { id }: with all it runs
        inline constexpr wchar_t LimitProject[] = L"limitProject";       // { project, cpuLimit, memoryLimit, fullSpeed }
        inline constexpr wchar_t ShapeProject[] = L"shapeProject";       // { project, folders?, instructions? }: what its agents read
        inline constexpr wchar_t NewTerminal[] = L"newTerminal";         // { project, text? }: a shell in its folder, and a command to run there; answered with terminalList, with opened
        inline constexpr wchar_t CloseTerminal[] = L"closeTerminal";     // { id }: with all that runs in it
        inline constexpr wchar_t WatchTerminal[] = L"watchTerminal";     // { id, on }: what it writes, now and as it comes; several at a time
        inline constexpr wchar_t TerminalInput[] = L"terminalInput";     // { id, data }: keys, as xterm.js sends them
        inline constexpr wchar_t TerminalSize[] = L"terminalSize";       // { id, columns, rows }
        inline constexpr wchar_t TerminalRun[] = L"terminalRun";         // { id, text }: a command from the box under it
        inline constexpr wchar_t TerminalComplete[] = L"terminalComplete"; // { id, token, text, caret }: Tab in that box; answered with terminalAnswer
        inline constexpr wchar_t TerminalPast[] = L"terminalPast";       // { id }: its shell's history and own names; answered with terminalAnswer
        inline constexpr wchar_t SetPhone[] = L"setPhone";               // { id, on }: the agent's own app can follow and steer it
        inline constexpr wchar_t Seen[] = L"seen";                       // { ids }: those in the window that is in front
        // { id, path? }: which files it has changed, or how one of them; answered with { id, files: [{ path, new, added, removed }] } or { id, path, blocks }
        inline constexpr wchar_t Edits[] = L"edits";
        inline constexpr wchar_t Tokens[] = L"tokens";                   // { id?, project? }: answered with { id, project, days: [Usage::Tokens], names, counting }
        inline constexpr wchar_t Permissions[] = L"permissions";         // { number? }: answered with { answers, more } - Chat::Answered, the latest first - or { answer } for the one with that number
        inline constexpr wchar_t HandOver[] = L"handOver";               // { id, agent }: answered with { id, agent, folder, text }, the first message to another agent
        inline constexpr wchar_t Committed[] = L"committed";             // { ids, commits: [{ id, title, files }] }: came in the folder they work in
        inline constexpr wchar_t NewWorktree[] = L"newWorktree";         // { folder, name, branch, remote }: a working copy, and a conversation in it
        // { folder, what: commit or sync, language }: git work by an agent that keeps no conversation; answered with chore, more than once
        inline constexpr wchar_t DoChore[] = L"doChore";
        inline constexpr wchar_t CheckWorktree[] = L"checkWorktree";     // { id }: what would be lost with it
        inline constexpr wchar_t RemoveWorktree[] = L"removeWorktree";   // { id, branch, seen }
        inline constexpr wchar_t LookAtAgents[] = L"lookAtAgents";       // answered with agents, once they have been looked for
        inline constexpr wchar_t LookAtPlans[] = L"lookAtPlans";         // while the window is seen: agents, when more of a plan is used
        inline constexpr wchar_t LookAtReport[] = L"lookAtReport";       // { agent }: whose plan it is and what its limits went to; answered with report, more than once while it is asked
        inline constexpr wchar_t LookAtServers[] = L"lookAtServers";     // { project }: the MCP servers each agent has there; answered with servers, more than once while it is asked
        inline constexpr wchar_t SwitchServer[] = L"switchServer";       // { project, agent, server, on }: there, for good
        inline constexpr wchar_t SetUpAgent[] = L"setUpAgent";           // { agent, what: install, signIn or key }; key: it has another one now, or none
        inline constexpr wchar_t DeleteStored[] = L"deleteStored";       // every conversation that Agentur keeps
        inline constexpr wchar_t WatchUse[] = L"watchUse";               // { on }: usage, every other second
        // Host -> UI
        // { agents: [{ id, state: looking, missing or there, version, signedIn?, key: own, windows or empty, models?, modes?: as a conversation's, plan?: Usage::Plan }] }
        inline constexpr wchar_t AgentStates[] = L"agents";
        inline constexpr wchar_t Report[] = L"report";                   // { agent, report: Usage::Report, asking }
        // { project, agent, servers: [Agents::Server], told, asking, switching, refused, why }: refused: the last change was not made
        inline constexpr wchar_t Servers[] = L"servers";
        // { folder, what } and one of: begun; part: { text } or { step, command }; over, with failed and problem: noAgent, busy
        inline constexpr wchar_t Chore[] = L"chore";
        inline constexpr wchar_t Deleted[] = L"deleted";                 // { id }
        inline constexpr wchar_t TerminalList[] = L"terminalList";       // { terminals: [{ id, project, name, failed, busy, waits, folder, last? }], opened? }: all of them
        // { id, data, whole }: what it has written since the last, escapes and all; with whole, all that is kept, for a terminal drawn anew
        inline constexpr wchar_t TerminalOutput[] = L"terminalOutput";
        // { id, what } and: completed: { token, from, length, all: [{ text, name, kind, about }] }; past: { history, names }
        inline constexpr wchar_t TerminalAnswer[] = L"terminalAnswer";
        inline constexpr wchar_t Conversation[] = L"conversation";       // { conversation, show? } - new, or changed
        inline constexpr wchar_t Conversations[] = L"conversations";     // { conversations, drafts? } - all of them
        inline constexpr wchar_t Commands[] = L"commands";               // { id, commands: [{ name, about, hint }] }
        inline constexpr wchar_t Projects[] = L"projects";               // { projects }
        inline constexpr wchar_t Found[] = L"found";                     // { number, results: [{ id, text, place }] }
        inline constexpr wchar_t Usage[] = L"usage";                     // { shares?, labels: [{ project, text }], refused } - Core::Usage::Shares
        // { id, items } and one of: reset, with before, after and at; older, with before; newer, with after; under, the call they are steps of
        inline constexpr wchar_t Items[] = L"items";
        // { what: made, checked or removed, id, problem } and for checked { folder, branch, files, fileCount, commits, seen }
        inline constexpr wchar_t Worktree[] = L"worktree";
        inline constexpr wchar_t State[] = L"state";               // { settings } - once, answering hello
        inline constexpr wchar_t Settings[] = L"settings";         // { settings }
        inline constexpr wchar_t ShortcutTaken[] = L"shortcutTaken"; // { on }: another program has the quick window's
        inline constexpr wchar_t OpenSettings[] = L"openSettings";
        inline constexpr wchar_t OpenQuick[] = L"openQuick";
        inline constexpr wchar_t Wait[] = L"wait";                 // shows nothing, and is ready for the shortcut
        inline constexpr wchar_t OpenConversation[] = L"openConversation"; // { id }
        inline constexpr wchar_t OpenUse[] = L"openUse";           // { project }
        // Either way
        inline constexpr wchar_t OpenMain[] = L"openMain";
        inline constexpr wchar_t Quit[] = L"quit";
    }

    using Message = Core::Json::Value;

    Message Make(wchar_t const* type);
    std::wstring TypeOf(Message const& message);

    class Endpoint
    {
    public:
        Endpoint(wchar_t const* className, std::function<void(Message const&)> received);
        ~Endpoint();

        Endpoint(Endpoint const&) = delete;
        Endpoint& operator=(Endpoint const&) = delete;

        HWND Hwnd() const { return m_hwnd; }

        /// Waits for the other side to take it, a second at most.
        bool Send(HWND to, Message const& message) const;

        /// Sent from a thread of its own, in order.
        void Post(HWND to, Message const& message);

    private:
        static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
        void Drain();
        void SendLoop();

        HWND m_hwnd{};
        std::function<void(Message const&)> m_received;
        std::deque<Message> m_inbox;
        bool m_drainPosted{ false };

        std::mutex m_outLock;
        std::condition_variable m_outWake;
        std::deque<std::pair<HWND, Message>> m_outbox;
        bool m_stopping{ false };
        std::thread m_sender;
    };
}
