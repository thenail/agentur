#pragma once

#include <string>
#include <vector>
#include "Json.h"

namespace Agentur::Core::Agents
{
    /// An MCP server that an agent has in a project, as its own program tells
    /// it (DESIGN.md section 8, "MCP servers").
    struct Server
    {
        std::wstring Name;
        /// Where it is set up, in the agent's own word: "user", "project",
        /// "local", "plugin", "claudeai" and the like; or empty.
        std::wstring Source;
        /// connected, pending, failed, needs-auth or disabled.
        std::wstring State;
        /// How many tools it has, or -1 while that is not known.
        int Tools{ -1 };

        bool Off() const { return State == L"disabled"; }
        bool operator==(Server const&) const = default;
    };

    /// What one of the agent's programs has said about them.
    struct Servers
    {
        std::vector<Server> All;
        /// The list has come.
        bool Told{ false };
        /// Some are still starting, and may tell more when asked again.
        bool Starting{ false };
        /// More may come from elsewhere, such as claude.ai, when asked again.
        bool More{ false };
        /// The change that was asked for is made, or why not.
        bool Switched{ false };
        std::wstring Refused;
    };

    Json::Value ToJson(std::vector<Server> const& servers);
    std::vector<Server> ServersFromJson(Json::Value const* list);
}
