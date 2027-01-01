#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <windows.h>
#include "Agents/Servers.h"
#include "Agents/Session.h"
#include "Chat/Describe.h"
#include "Usage/Tokens.h"

namespace Agentur::Core::Agents
{
    /// How a process of an agent's is started.
    struct Launch
    {
        std::vector<std::wstring> Arguments;
        std::vector<std::pair<std::wstring, std::wstring>> Environment;
    };

    /// A process's sign that it has a conversation open.
    struct Mark
    {
        std::wstring Session;
        unsigned long Process{ 0 };
        FILETIME Time{};
    };

    /// An agent that Agentur can talk to, and what is different about it.
    /// Everything outside this folder asks here, and never which one it is
    /// (DESIGN.md section 6).
    struct Agent
    {
        /// What the store and the settings know it by.
        std::wstring Id;
        Chat::Names Names;
        /// For a label: "Copilot".
        std::wstring Short;
        /// Whose it is and what account it needs, for who chooses one: a key
        /// in the strings table. Free: it can be used without any.
        std::wstring About;
        bool Free{ false };

        /// Its program, and where that is when it is not in PATH.
        std::wstring Program;
        std::vector<std::wstring> Folders;
        /// What winget knows it by.
        std::wstring Package;
        /// How it is asked to sign in, in a terminal.
        std::vector<std::wstring> SignIn;
        /// How it is asked whether it is signed in, and what its answer says;
        /// empty for one that cannot be asked.
        std::vector<std::wstring> AskSignedIn;
        std::optional<bool> (*SignedIn)(std::string_view answer){ nullptr };

        /// When this is set, what it does is paid for by use.
        std::wstring KeyVariable;

        /// Its conversations are read from files of its own
        /// (Claude/Transcript.h). Otherwise it is asked for them
        /// (Acp/Listing.h), and tells what is in one when it takes it up.
        bool HasFiles{ false };

        /// Has an app of its own for the phone (Session::SetRemote).
        bool Remote{ false };

        std::function<std::unique_ptr<Session>(Session::Sender)> Make;
        /// copyOf: goes on in a copy of that conversation, for an agent that
        /// has files.
        std::function<Launch(Session const&, std::wstring const& copyOf)> Start;
        /// Those open in any process, by their ids, and the process that says
        /// so. What it says is old when that process has ended: each file it
        /// comes from has its time with it. For agents without files.
        std::function<std::vector<Mark>()> Open;
        /// When something was last noted in a conversation, in milliseconds
        /// since 1970, or 0; without reading it. For agents without files.
        std::function<double(std::wstring const& session)> Changed;
        /// To go on with a conversation in a terminal.
        std::function<std::vector<std::wstring>(std::wstring const& session)> InTerminal;

        /// To ask how much of the user's plan is used: its arguments, the
        /// lines to write, and what it answers, which is taken off what was heard. Empty for an
        /// agent that does not tell.
        std::vector<std::wstring> PlanArguments;
        std::vector<std::string> (*PlanQuestion)(){ nullptr };
        std::optional<std::vector<Usage::Limit>> (*PlanAnswer)(std::string& heard){ nullptr };
        /// The same for whose plan it is and what the limits went to: adds
        /// what was heard to it, and is true when that was all. The limits
        /// come too, when it tells them. Empty for an agent that does not.
        std::vector<std::string> (*ReportQuestion)(){ nullptr };
        bool (*ReportAnswer)(std::string& heard, Usage::Report& report, std::vector<Usage::Limit>& limits){ nullptr };
        /// The page with the user's plan.
        std::wstring PlanPage;

        /// The modes that it has with every model (Session::Modes), so that
        /// one can be chosen before it runs. Empty when only it can tell.
        std::vector<std::wstring> Modes;

        /// Adds to what Start made, so that it has the tools for the to-do
        /// list and uses them without asking (Todo/TodoServer.h): settings
        /// is what Claude Code reads with --mcp-config.
        void (*WithTodo)(std::wstring const& settings, Launch& launch){ nullptr };
        /// More arguments for Start, for a conversation about all projects
        /// (Central.h): lets it read in their folders without asking, and
        /// tells it about them. One with a RulesVariable reads that there.
        /// In another project: the folders the user has added to it, and the
        /// user's own instructions for it (Instructions.h); about may be empty.
        std::vector<std::wstring> (*WithProjects)(std::vector<std::wstring> const& folders, std::wstring const& about){ nullptr };
        /// Names more folders to read instructions from, separated by commas.
        /// For an agent that is not told by the tools how to keep the list.
        std::wstring RulesVariable;

        /// The MCP servers it has in a project, and turning one on or off
        /// there (DESIGN.md section 8, "MCP servers"): what to start with, in
        /// the project's folder; what to write, with the change first if there
        /// is a server to change; what the answer says, which is taken off what
        /// was heard; and what to write to ask again while some are starting.
        /// Empty for an agent that cannot.
        std::vector<std::wstring> ServerArguments;
        std::vector<std::string> (*ServersQuestion)(std::wstring_view server, bool on){ nullptr };
        void (*ServersAnswer)(std::string& heard, Servers& into){ nullptr };
        std::string (*ServersAgain)(){ nullptr };

        /// To count the tokens of a conversation, for an agent without files
        /// (Usage/Tokens.h): what to start it with, and the replies in all it
        /// answers. Empty for an agent that cannot tell.
        std::vector<std::wstring> (*RepliesArguments)(std::wstring const& session){ nullptr };
        std::vector<Usage::Reply> (*RepliesIn)(std::string_view answer){ nullptr };

        /// How it updates itself, when winget did not install it: its
        /// arguments; one from winget is updated by winget. Agentur does it
        /// when it starts and twice a day (Conversations::UpdateTools).
        /// Empty for one Agentur leaves alone.
        std::vector<std::wstring> Update;
        /// Whether the user has turned its updates off; none when it has no
        /// such setting.
        bool (*UpdatesOff)(){ nullptr };
    };

    std::vector<Agent> const& All();
    /// The first one when there is none with that id.
    Agent const& Of(std::wstring_view id);
    /// Which one a new conversation gets: the last one used, or when that is
    /// not on this PC, the first that is. there: nothing while it is looked for.
    std::wstring Preferred(std::wstring_view last, std::function<std::optional<bool>(std::wstring const&)> const& there);
}
