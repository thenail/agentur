#pragma once

#include <optional>
#include <string>
#include <vector>
#include "Agents/Servers.h"
#include "Agents/Session.h"
#include "Json.h"
#include "Usage/Plan.h"
#include "Usage/Report.h"

/// Claude Code's control messages. They are typed in Anthropic's Agent SDK
/// (sdk.d.ts) but not documented, and may change: everything that knows their
/// form is in this file (DESIGN.md section 6).
namespace Agentur::Core::Agents::Claude::Control
{
    /// The arguments Claude Code is started with, to speak JSON both ways.
    /// The permission mode ("manual", "acceptEdits", ...) is always given:
    /// left out, Claude Code takes the user's own default for its terminal,
    /// which can be to ask about nothing. An empty one becomes "manual".
    /// model and effort may be empty, for the user's own; resume is the id of a
    /// conversation to go on with, or empty; fork leaves that one as it is and
    /// goes on in a copy. chrome turns Claude in Chrome on.
    std::vector<std::wstring> Arguments(std::wstring_view permissionMode, std::wstring_view model = {},
                                        std::wstring_view resume = {}, std::wstring_view effort = {}, bool fork = false,
                                        bool chrome = false);

    /// Whether the user has turned Claude in Chrome on for all their
    /// conversations, with /chrome in a terminal. Tested with 2.1.337: started
    /// with -p, Claude Code leaves it off all the same unless it is given
    /// --chrome. ChromeOnIn reads it from the text of Claude Code's own
    /// settings, ChromeOn from its file: .claude.json in CLAUDE_CONFIG_DIR, or
    /// else in the user's folder. Nothing else in it is read.
    bool ChromeOnIn(std::string_view config);
    bool ChromeOn();

    /// Whether the user, or their organisation, has turned Claude Code's
    /// updates off. Started only by Agentur, it never updates itself: it
    /// looks for updates only in a terminal. So Agentur runs `claude update`
    /// unless this is so; that command does not ask (tested with 2.1.358).
    /// Off is: one of UpdateVariables in Agentur's environment, or in "env" of
    /// settings.json (in CLAUDE_CONFIG_DIR, or else in .claude in the user's
    /// folder) or of an organisation's settings; or "autoUpdates": false in
    /// .claude.json, unless "autoUpdatesProtectedForNative" is there too, as
    /// Claude Code itself takes it (claude doctor says "enabled" then).
    /// An organisation's are: remote-settings.json beside settings.json, where
    /// Claude Code keeps what the admin console says; "Settings" in
    /// SOFTWARE\Policies\ClaudeCode of the registry, of the PC and of the user;
    /// managed-settings.json and managed-settings.d in ClaudeCode in Program
    /// Files; and the file in ProgramData that older versions read. Claude
    /// Code takes the first of them that says anything. Here one that says
    /// off is enough: an update too few is better than one that was forbidden.
    /// UpdatesOffIn reads their text.
    inline constexpr wchar_t const* UpdateVariables[]{ L"DISABLE_AUTOUPDATER", L"DISABLE_UPDATES" };
    bool UpdatesOffIn(std::string_view settings, std::string_view config, std::vector<std::string> const& managed,
                      std::vector<std::wstring> const& variables);
    bool UpdatesOff();

    /// Set for the process: without it, version 2.1.337 leaves out the task
    /// list when it is not run in a terminal.
    inline constexpr wchar_t TaskListVariable[] = L"CLAUDE_CODE_ENABLE_TODO_TOOLS";
    /// Also set: without it, version 2.1.337 not run in a terminal suggests
    /// what to say next only while a switch on Anthropic's side is on, and
    /// after eight turns in which it has seen nobody at its own keyboard
    /// (there is none here) only now and then, and fewer after some go unused.
    inline constexpr wchar_t SuggestionVariable[] = L"CLAUDE_CODE_ENABLE_PROMPT_SUGGESTION";

    /// From what `claude auth status` writes. Nothing else in it is read: it
    /// has the user's address too.
    std::optional<bool> SignedIn(std::string_view answer);

    /// A request of ours: { subtype, ... }.
    std::string Request(std::wstring_view requestId, Json::Value request);

    /// Changes the effort of a running process; empty is the model's own.
    /// Tested with 2.1.337: it holds at once, without a restart.
    Json::Value SetEffort(std::wstring_view level);

    /// The level in use, from the answer to a get_settings request. Nothing
    /// else in it is read: it holds all of the user's settings.
    std::wstring EffortIn(Json::Value const& settings);

    /// The answer to a request of Claude Code's.
    std::string Reply(std::wstring_view requestId, Json::Value response);
    std::string ReplyError(std::wstring_view requestId, std::wstring_view error);

    /// What the user wrote.
    /// id: Claude Code tells with it when the agent reads it.
    std::string UserMessage(Message const& message, std::wstring const& id = {});

    /// The first line sent; answered with what the session can do. Says too
    /// that background tasks can be stopped one by one here, so that stopping
    /// a turn leaves them running.
    std::string Initialize(std::wstring_view requestId);

    using Agents::Model;

    struct Session
    {
        std::wstring Version;
        std::wstring PermissionMode;
        std::vector<Model> Models;
        std::vector<Chat::Command> Commands;
        /// Whether Remote Control can be turned on (section 6).
        bool RemoteAvailable{ false };
    };

    /// Its slash commands, less those that are only its own.
    std::vector<Chat::Command> CommandsIn(Json::Value const& holder);

    /// To ask how much of the plan is used, without a prompt: what to start
    /// with, what to write, and what the answer says. Nothing for a line that
    /// is not the answer. None of the user's MCP servers are started for it.
    std::vector<std::wstring> PlanArguments();
    std::vector<std::string> PlanQuestion();
    std::optional<std::vector<Usage::Limit>> PlanAnswer(std::string_view line);

    /// To ask for what the limits went to as well, which can take it a
    /// minute: it reads the user's conversations for it.
    std::vector<std::string> ReportQuestion();
    /// Adds what a line of the answer says, whose account it is first. True
    /// for the last.
    bool ReportAnswer(std::string_view line, Usage::Report& report);

    /// The MCP servers it has in a project, and turning one on or off there
    /// for good (DESIGN.md section 8, "MCP servers"). Started in the project's
    /// folder, with the user's servers, which it starts to tell of them. The
    /// change, if any, is made first. Tested with 2.1.337: it is kept in the
    /// project's entry of ~/.claude.json, which a worktree shares, and which is
    /// named by the folder as it is written, so that c:\ and C:\ have one each.
    std::vector<std::wstring> ServerArguments();
    std::vector<std::string> ServersQuestion(std::wstring_view server, bool on);
    /// To ask again while some are starting.
    std::string ServersAgain();
    /// Adds what a line says.
    void ServersAnswer(std::string_view line, Servers& into);

    /// A piece of git work asked for in the Changes view, such as Commit or
    /// Sync (DESIGN.md section 11): a process in the project's folder that
    /// keeps no conversation, may run git and read, and is refused all else
    /// without being asked. about: what it is told of where it runs; model
    /// and effort as chosen in Settings, none for Claude Code's own. Tested
    /// with 2.1.337.
    std::vector<std::wstring> ChoreArguments(std::wstring_view about, std::wstring_view model = {}, std::wstring_view effort = {});
    /// What it says that is shown: its words, a command it runs with what
    /// that is for, or that it is over.
    struct ChorePart
    {
        std::wstring Text, Step, Command;
        bool Over{ false }, Failed{ false };
    };
    std::vector<ChorePart> ReadChore(std::string_view line);

    /// The same from a "rate_limit_event", which comes with the replies.
    std::vector<Usage::Limit> LimitsIn(Json::Value const& info);

    /// The answer to Initialize, or nothing when the line is something else
    /// or the answer is an error.
    std::optional<Session> ParseInitialized(std::string_view line, std::wstring_view requestId);
}
