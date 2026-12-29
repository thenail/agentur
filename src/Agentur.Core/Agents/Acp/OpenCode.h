#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Agents/Agent.h"
#include "Usage/Plan.h"
#include "Usage/Tokens.h"

/// What is OpenCode's own when it speaks ACP (DESIGN.md section 6). Recorded
/// from OpenCode 2.7.0. Its settings come in the environment: it asks before
/// nothing unless it is told to, and takes its MCP servers there too.
namespace Agentur::Core::Agents::Acp::OpenCode
{
    inline constexpr wchar_t SettingsVariable[] = L"OPENCODE_CONFIG_CONTENT";

    /// It asks before it edits or runs something, unless the mode says it
    /// need not.
    Launch Start(std::wstring const& mode);
    /// The servers of settings, as Claude Code reads them with --mcp-config,
    /// in its settings.
    void WithServers(std::wstring const& settings, Launch& launch);

    /// The tokens of each reply in a conversation, from what
    /// `opencode session export` writes.
    std::vector<std::wstring> RepliesArguments(std::wstring const& session);
    std::vector<Usage::Reply> RepliesIn(std::string_view answer);

    /// How much of the plan is used, asked of its server: OpenCode Go's limits
    /// for 5 hours, a week and a month ("five_hour", "seven_day", "month"),
    /// and the workspace's budgets ("budget:" and the budget's id). Nothing
    /// when nobody is signed in, or nothing yet while the answer is not whole.
    std::vector<std::wstring> PlanArguments();
    std::vector<std::string> PlanQuestion();
    std::optional<std::vector<Usage::Limit>> PlanAnswer(std::string& heard);
}
