#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>
#include "Agents/Message.h"
#include "Chat/Mentions.h"
#include "Event.h"
#include "Git/View.h"
#include "Json.h"
#include "Repositories.h"
#include "Settings.h"
#include "Ui/MainModel.h"
#include "Usage/Meter.h"

namespace Agentur
{
    /// What the UI process's windows share: the host's state as last heard,
    /// and the ways of asking the host for something.
    struct Services
    {
        Core::AppSettings Settings;

        /// The conversations, oldest first, as the host last told of them
        /// (Conversations::Status).
        std::vector<Core::Json::Value> Conversations;
        std::vector<Core::Ui::Project> Projects;
        /// The projects' terminals (Terminals::Status).
        std::vector<Core::Json::Value> Terminals;
        /// Written and not sent, by conversation; "" is the empty chat's.
        std::map<std::wstring, Core::Agents::Message> Drafts;
        /// What the app put in the empty chat's box last, for the user to send.
        std::wstring Put;
        /// The agents' commands, by conversation.
        std::map<std::wstring, std::vector<Core::Chat::Command>> Commands;

        /// The agents' programs, as the host last told of them.
        std::vector<Core::Json::Value> Agents;

        /// While this window has asked for it, what the agents take.
        Core::Usage::Shares Usage;
        /// The projects that take much, and how much.
        std::map<long long, std::wstring> Takes;
        /// Windows did not accept a limit.
        bool LimitRefused{ false };

        /// What has changed in the projects.
        std::unique_ptr<Repositories> Git;

        /// Commit or Sync in the Changes view, by folder (DESIGN.md section
        /// 11): what the agent has said, as the host passed it on. Kept until
        /// the next one there, or until the user closes it, and never stored.
        /// One that went well also goes once the files change after it.
        struct Chore
        {
            std::wstring What;
            /// [{ text } or { step, command }]
            Core::Json::Value Said = Core::Json::Value::MakeArray();
            bool Running{ false }, Failed{ false };
            /// noAgent or busy, when it did not begin.
            std::wstring Problem;
            /// GetTickCount64 when it was over; 0 while it runs.
            ULONGLONG Ended{ 0 };
        };
        std::map<std::wstring, Chore> Chores;

        std::function<void(Core::Json::Value const&)> Send;
        /// What a window shows, and whether it is the one in front: the host
        /// is told of all of them together. 0 is the main window.
        std::function<void(int window, std::vector<std::wstring> const& ids, bool front)> Looks;
        /// For the probe: opens or hides the quick window, or writes in it.
        std::function<void(std::wstring const& text)> Quick;
        /// Another program has the quick window's shortcut.
        bool ShortcutTaken{ false };

        /// Sends Settings, as changed here, to the host, which keeps them.
        std::function<void()> SaveSettings;

        Event<> SettingsChanged;
        /// The id of one that is new or changed, and whether to show it.
        Event<std::wstring const&, bool> ConversationChanged;
        Event<> ProjectsChanged;
        /// With the id of one just opened, to be shown.
        Event<std::wstring const&> TerminalsChanged;
        /// What a terminal has written, for the one the window watches.
        Event<Core::Json::Value const&> TerminalOutputArrived;
        /// What its shell says to the box under it (Link::Type::TerminalAnswer).
        Event<Core::Json::Value const&> TerminalAnswered;
        Event<> AgentsChanged;
        Event<> UsageChanged;
        Event<Core::Json::Value const&> ItemsArrived;
        /// What a conversation has changed itself, as asked for.
        Event<Core::Json::Value const&> EditsArrived;
        /// What the user has allowed and denied, as asked for.
        Event<Core::Json::Value const&> PermissionsArrived;
        Event<Core::Json::Value const&> TokensArrived;
        /// Whose plan it is and what its limits went to, as asked for.
        Event<Core::Json::Value const&> ReportArrived;
        /// The MCP servers that an agent has in a project, as asked for.
        Event<Core::Json::Value const&> ServersArrived;
        /// A conversation as the first message to another agent.
        Event<Core::Json::Value const&> HandedOver;
        /// A working copy was made, looked at or removed, or was not.
        Event<Core::Json::Value const&> WorktreeAnswered;
        /// The folder of a Chore that has changed.
        Event<std::wstring const&> ChoreChanged;
        /// The answer to a search.
        Event<Core::Json::Value const&> Found;
    };
}
