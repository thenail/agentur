#include "pch.h"
#include "Agents/Agent.h"
#include "Agents/Acp/Listing.h"
#include "Agents/Acp/OpenCode.h"
#include "Agents/Acp/Session.h"
#include "Agents/Claude/Session.h"
#include "Others/Others.h"
#include "Todo/TodoServer.h"
#include <algorithm>

namespace Agentur::Core::Agents
{
    std::vector<Agent> const& All()
    {
        static std::vector<Agent> const all{
            { L"claude", { L"Claude Agent", L"Claude Code" }, L"Claude", L"AboutClaude", false,
              L"claude.exe", { LR"(%USERPROFILE%\.local\bin)", LR"(%LOCALAPPDATA%\Microsoft\WinGet\Links)" }, L"Anthropic.ClaudeCode",
              { L"auth", L"login" }, { L"auth", L"status" }, Claude::Control::SignedIn, L"ANTHROPIC_API_KEY", true, true,
              [](Session::Sender send) { return std::make_unique<Claude::Session>(std::move(send)); },
              [](Session const& session, std::wstring const& copyOf)
              {
                  return Launch{ Claude::Control::Arguments(session.Mode(), session.Model(), copyOf.empty() ? session.Id() : copyOf, session.Effort(), !copyOf.empty(),
                                                                 Claude::Control::ChromeOn()),
                                 { { Claude::Control::TaskListVariable, L"1" }, { Claude::Control::SuggestionVariable, L"1" } } };
              },
              {}, {},
              [](std::wstring const& session) { return std::vector<std::wstring>{ L"--resume", session }; },
              Claude::Control::PlanArguments(), Claude::Control::PlanQuestion,
              [](std::string& heard) -> std::optional<std::vector<Usage::Limit>>
              {
                  for (size_t end; (end = heard.find('\n')) != std::string::npos;)
                  {
                      auto limits = Claude::Control::PlanAnswer(std::string_view(heard).substr(0, end));
                      heard.erase(0, end + 1);
                      if (limits) return limits;
                  }
                  return std::nullopt;
              },
              Claude::Control::ReportQuestion,
              [](std::string& heard, Usage::Report& report, std::vector<Usage::Limit>& limits)
              {
                  for (size_t end; (end = heard.find('\n')) != std::string::npos;)
                  {
                      auto line = heard.substr(0, end);
                      heard.erase(0, end + 1);
                      if (!Claude::Control::ReportAnswer(line, report)) continue;
                      limits = Claude::Control::PlanAnswer(line).value_or(std::vector<Usage::Limit>{});
                      return true;
                  }
                  return false;
              },
              L"https://claude.ai/settings/usage",
              { L"default", L"acceptEdits", L"plan", L"bypassPermissions" },
              [](std::wstring const& settings, Launch& launch)
              {
                  // Each of the others' tools by name, so that it asks before run_in_terminal.
                  auto allowed = std::wstring(L"mcp__") + Todo::ServerName;
                  for (auto const& tool : Others::FreeTools()) allowed += std::wstring(L",mcp__") + Others::ServerName + L"__" + tool;
                  launch.Arguments.insert(launch.Arguments.end(), { L"--mcp-config", settings, L"--allowedTools", allowed });
              },
              [](std::vector<std::wstring> const& folders, std::wstring const& about)
              {
                  std::vector<std::wstring> arguments;
                  if (!folders.empty()) arguments.push_back(L"--add-dir");
                  arguments.insert(arguments.end(), folders.begin(), folders.end());
                  if (!about.empty()) arguments.insert(arguments.end(), { L"--append-system-prompt", about });
                  return arguments;
              },
              {},
              Claude::Control::ServerArguments(), Claude::Control::ServersQuestion,
              [](std::string& heard, Servers& into)
              {
                  for (size_t end; (end = heard.find('\n')) != std::string::npos;)
                  {
                      Claude::Control::ServersAnswer(std::string_view(heard).substr(0, end), into);
                      heard.erase(0, end + 1);
                  }
              },
              Claude::Control::ServersAgain, nullptr, nullptr,
              { L"update" }, Claude::Control::UpdatesOff },
            { L"copilot", { L"GitHub Copilot", L"Copilot CLI" }, L"Copilot", L"AboutCopilot", false,
              L"copilot.exe", { LR"(%LOCALAPPDATA%\Microsoft\WinGet\Links)" }, L"GitHub.Copilot", { L"login" }, {}, nullptr, {}, false, false,
              [](Session::Sender send) { return std::make_unique<Acp::Session>(std::move(send)); },
              [](Session const&, std::wstring const&) { return Launch{ Acp::Arguments(), { { L"COPILOT_AUTO_UPDATE", L"false" } } }; },
              [] { return Acp::Marks(); }, [](std::wstring const& session) { return Acp::Changed(session); },
              [](std::wstring const& session) { return std::vector<std::wstring>{ L"--resume=" + session }; },
              Acp::PlanArguments(), Acp::PlanQuestion, Acp::PlanAnswer, nullptr, nullptr, L"https://github.com/settings/copilot", {},
              [](std::wstring const& settings, Launch& launch)
              {
                  launch.Arguments.insert(launch.Arguments.end(), { L"--additional-mcp-config", settings, std::wstring(L"--allow-tool=") + Todo::ServerName });
                  // Each of the others' tools by name, so that it asks before run_in_terminal.
                  for (auto const& tool : Others::FreeTools()) launch.Arguments.push_back(std::wstring(L"--allow-tool=") + Others::ServerName + L"(" + tool + L")");
              },
              [](std::vector<std::wstring> const& folders, std::wstring const&)
              {
                  std::vector<std::wstring> arguments;
                  for (auto const& each : folders) arguments.insert(arguments.end(), { L"--add-dir", each });
                  return arguments;
              },
              L"COPILOT_CUSTOM_INSTRUCTIONS_DIRS" },
            // It has its own model for free, and asks for no account; one
            // signs in only to use another's (DESIGN.md section 6).
            { L"opencode", { L"OpenCode", L"OpenCode" }, L"OpenCode", L"AboutOpenCode", true,
              L"opencode.exe", { LR"(%LOCALAPPDATA%\Microsoft\WinGet\Links)", LR"(%APPDATA%\npm\node_modules\@opencode\cli\bin)" }, L"Anomaly.OpenCode",
              { L"auth", L"login" }, {}, nullptr, {}, false, false,
              [](Session::Sender send) { return std::make_unique<Acp::Session>(std::move(send)); },
              [](Session const& session, std::wstring const&) { return Acp::OpenCode::Start(session.Mode()); },
              // Its conversations are in a database of its own.
              [] { return std::vector<Mark>{}; }, [](std::wstring const&) { return 0.0; },
              [](std::wstring const& session) { return std::vector<std::wstring>{ L"--session", session }; },
              Acp::OpenCode::PlanArguments(), Acp::OpenCode::PlanQuestion, Acp::OpenCode::PlanAnswer, nullptr, nullptr, {}, { L"default", L"plan" },
              [](std::wstring const& settings, Launch& launch) { Acp::OpenCode::WithServers(settings, launch); },
              nullptr, {}, {}, nullptr, nullptr, nullptr,
              Acp::OpenCode::RepliesArguments, Acp::OpenCode::RepliesIn },
        };
        return all;
    }

    Agent const& Of(std::wstring_view id)
    {
        auto found = std::find_if(All().begin(), All().end(), [&](auto const& agent) { return agent.Id == id; });
        return found == All().end() ? All().front() : *found;
    }

    std::wstring Preferred(std::wstring_view last, std::function<std::optional<bool>(std::wstring const&)> const& there)
    {
        auto const& id = Of(last).Id;
        if (there(id).value_or(true)) return id;
        for (auto const& each : All())
            if (there(each.Id).value_or(false)) return each.Id;
        return id;
    }
}
