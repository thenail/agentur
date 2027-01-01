#include "Test.h"
#include "Agents/Agent.h"
#include "Agents/Claude/Control.h"
#include "Agents/Claude/Session.h"
#include <algorithm>

namespace Control = Agentur::Core::Agents::Claude::Control;

TEST(Control_PermissionModeIsAlwaysGiven)
{
    for (auto [asked, given] : { std::pair{ L"", L"manual" }, std::pair{ L"acceptEdits", L"acceptEdits" } })
    {
        auto arguments = Control::Arguments(asked);
        auto at = std::find(arguments.begin(), arguments.end(), L"--permission-mode");
        CHECK(at != arguments.end() && at + 1 != arguments.end());
        CHECK_EQ(std::wstring(given), *(at + 1));
        // Can be chosen later, but is never how it begins by itself.
        CHECK(std::find(arguments.begin(), arguments.end(), L"--allow-dangerously-skip-permissions") != arguments.end());
        CHECK(std::find(arguments.begin(), arguments.end(), L"--dangerously-skip-permissions") == arguments.end());
    }
}

TEST(Control_ACopyNeedsSomethingToCopy)
{
    auto forks = [](std::vector<std::wstring> const& arguments)
    { return std::find(arguments.begin(), arguments.end(), L"--fork-session") != arguments.end(); };
    CHECK(forks(Control::Arguments(L"", L"", L"id", L"", true)));
    CHECK(!forks(Control::Arguments(L"", L"", L"id")));
    CHECK(!forks(Control::Arguments(L"", L"", L"", L"", true)));
}

TEST(Control_ChromeAsTheUserTurnedItOn)
{
    auto chrome = [](std::vector<std::wstring> const& arguments)
    { return std::find(arguments.begin(), arguments.end(), L"--chrome") != arguments.end(); };
    CHECK(chrome(Control::Arguments(L"", L"", L"", L"", false, true)));
    CHECK(!chrome(Control::Arguments(L"")));

    CHECK(Control::ChromeOnIn(R"({"numStartups":3,"claudeInChromeDefaultEnabled":true,"chromeExtension":{}})"));
    CHECK(!Control::ChromeOnIn(R"({"claudeInChromeDefaultEnabled":false})"));
    CHECK(!Control::ChromeOnIn(R"({"numStartups":3})"));
    CHECK(!Control::ChromeOnIn("not json"));
    CHECK(!Control::ChromeOnIn(""));
}

TEST(Control_UpdatesAreOffOnlyWhenTheUserSaysSo)
{
    auto off = [](std::string_view settings, std::string_view config = "", std::vector<std::string> const& managed = {}, std::wstring const& variable = L"")
    { return Control::UpdatesOffIn(settings, config, managed, { variable }); };
    CHECK(!off(""));
    CHECK(!off("not json", "not json", { "not json", "", "[]", R"({"env":1})" }));
    CHECK(!off(R"({"env":{"OTHER":"1"}})"));
    CHECK(off("", "", {}, L"1"));
    CHECK(!off("", "", {}, L"0"));
    CHECK(!off("", "", {}, L"False"));
    CHECK(Control::UpdatesOffIn("", "", {}, { L"", L"1" }));
    CHECK(off(R"({"env":{"DISABLE_AUTOUPDATER":"1"}})"));
    CHECK(off(R"({"env":{"DISABLE_AUTOUPDATER":true}})"));
    CHECK(off(R"({"env":{"DISABLE_AUTOUPDATER":1}})"));
    CHECK(!off(R"({"env":{"DISABLE_AUTOUPDATER":"0"}})"));
    // The stricter one, also when the other is there and says no.
    CHECK(off(R"({"env":{"DISABLE_UPDATES":"1"}})"));
    CHECK(off(R"({"env":{"DISABLE_AUTOUPDATER":"0","DISABLE_UPDATES":"1"}})"));
    CHECK(!off(R"({"env":{"DISABLE_UPDATES":"0"}})"));
    // An organisation's own settings, whichever of them says so.
    CHECK(off("", "", { R"({"env":{"DISABLE_AUTOUPDATER":"1"}})" }));
    CHECK(off("", "", { "", R"({"permissions":{}})", R"({"env":{"DISABLE_UPDATES":"1"}})" }));
    CHECK(!off("", "", { "", R"({"permissions":{}})" }));
    // Turned off in /config; but not when Claude Code itself goes on updating.
    CHECK(off("", R"({"numStartups":3,"autoUpdates":false})"));
    CHECK(!off("", R"({"autoUpdates":false,"autoUpdatesProtectedForNative":true})"));
    CHECK(!off("", R"({"autoUpdates":true})"));
}

TEST(Control_InitializeIsOneLine)
{
    CHECK_EQ(std::string(R"({"type":"control_request","request_id":"r1","request":{"subtype":"initialize","perTaskStopAffordance":true,"promptSuggestions":true}})"),
             Control::Initialize(L"r1"));
}

TEST(Control_AnswerIsRead)
{
    // The form version 2.1.337 answered in, cut down.
    auto session = Control::ParseInitialized(
        R"({"type":"control_response","response":{"subtype":"success","request_id":"r1","response":{)"
        R"("commands":[{"name":"compact"},{"name":"review"}],"models":[{"value":"default"},{"value":"haiku"},{"x":1}],)"
        R"("claude_code_version":"2.1.337","current_permission_mode":"default","remote_control_available":true}}})", L"r1");
    CHECK(session.has_value());
    CHECK_EQ(std::wstring(L"2.1.337"), session->Version);
    CHECK_EQ(std::wstring(L"default"), session->PermissionMode);
    CHECK_EQ(size_t(2), session->Models.size());
    CHECK_EQ(size_t{ 2 }, session->Commands.size());
    CHECK(session->RemoteAvailable);
}

TEST(Control_OtherLinesAreNotTheAnswer)
{
    CHECK(!Control::ParseInitialized(R"({"type":"system","subtype":"init"})", L"r1"));
    CHECK(!Control::ParseInitialized(R"({"type":"control_response","response":{"subtype":"error","request_id":"r1","error":"no"}})", L"r1"));
    CHECK(!Control::ParseInitialized(R"({"type":"control_response","response":{"subtype":"success","request_id":"r2","response":{}}})", L"r1"));
    CHECK(!Control::ParseInitialized("not json", L"r1"));
}

TEST(Control_SignedInIsRead)
{
    // As version 2.1.337 writes it, with an invented address.
    CHECK(Control::SignedIn("{\n  \"loggedIn\": true,\n  \"authMethod\": \"claude.ai\",\n  \"email\": \"a@example.invalid\"\n}") == std::optional(true));
    CHECK(Control::SignedIn("{\"loggedIn\":false,\"authMethod\":\"none\"}") == std::optional(false));
    for (auto other : { "", "not json", "[]", "{}", "{\"loggedIn\":\"yes\"}" }) CHECK(!Control::SignedIn(other));
}

TEST(Control_ServersAreAskedForInTheFolderWithTheUsersServers)
{
    auto arguments = Control::ServerArguments();
    // Its own servers are what is asked about.
    CHECK(std::find(arguments.begin(), arguments.end(), L"--strict-mcp-config") == arguments.end());
    CHECK(std::find(arguments.begin(), arguments.end(), L"--no-session-persistence") != arguments.end());
    auto asked = Control::ServersQuestion(L"", false);
    CHECK_EQ(size_t{ 2 }, asked.size());
    CHECK_EQ(std::string(R"({"type":"control_request","request_id":"servers","request":{"subtype":"mcp_status"}})"), asked[1]);
    CHECK_EQ(asked[1], Control::ServersAgain());
    // The change comes first, so that what is told is after it.
    auto changed = Control::ServersQuestion(L"claude.ai Docs", false);
    CHECK_EQ(size_t{ 3 }, changed.size());
    CHECK_EQ(std::string(R"({"type":"control_request","request_id":"switch","request":{"subtype":"mcp_toggle","serverName":"claude.ai Docs","enabled":false}})"), changed[1]);
    CHECK_EQ(asked[1], changed[2]);
}

TEST(Control_ServersAreRead)
{
    // As version 2.1.337 answered, cut down: tools while a server is
    // connected, and an older form's count.
    Agentur::Core::Agents::Servers heard;
    Control::ServersAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"servers","response":{"mcpServers":[)"
        R"({"name":"blender","status":"pending","scope":"user","source":"user","transport":"stdio","config":{"command":"x"}},)"
        R"({"name":"shapeword","status":"connected","scope":"user","tools":[{"name":"a"},{"name":"b"}]},)"
        R"({"name":"docs","status":"disabled","scope":"claudeai","toolCount":9},)"
        R"({"status":"connected"}]}}})", heard);
    CHECK(heard.Told && heard.Starting && !heard.More);
    CHECK_EQ(size_t{ 3 }, heard.All.size());
    CHECK_EQ(std::wstring(L"user"), heard.All[0].Source);
    CHECK_EQ(-1, heard.All[0].Tools);
    CHECK_EQ(2, heard.All[1].Tools);
    CHECK_EQ(std::wstring(L"user"), heard.All[1].Source);
    CHECK(heard.All[2].Off() && !heard.All[1].Off());
    CHECK_EQ(9, heard.All[2].Tools);
    CHECK_EQ(std::wstring(L"claudeai"), heard.All[2].Source);

    // Asked again: the new list is the list.
    Control::ServersAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"servers","response":{"mcpServers":[{"name":"blender","status":"connected","tools":[]}]}}})", heard);
    CHECK(heard.Told && !heard.Starting && !heard.More);
    CHECK_EQ(size_t{ 1 }, heard.All.size());
    CHECK_EQ(0, heard.All[0].Tools);

    // The claude.ai connectors may still come.
    Control::ServersAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"servers","response":{"mcpServers":[],"connectorsPending":true}}})", heard);
    CHECK(heard.More && !heard.Starting && heard.All.empty());
}

TEST(Control_ASwitchIsReadAndOtherLinesAreNot)
{
    Agentur::Core::Agents::Servers heard;
    for (auto other : { R"({"type":"system","subtype":"init"})", R"({"type":"control_response","response":{"subtype":"success","request_id":"start","response":{}}})", "not json" })
        Control::ServersAnswer(other, heard);
    CHECK(!heard.Told && !heard.Switched && heard.Refused.empty());
    Control::ServersAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"switch"}})", heard);
    CHECK(heard.Switched && !heard.Told);
    Agentur::Core::Agents::Servers refused;
    Control::ServersAnswer(R"({"type":"control_response","response":{"subtype":"error","request_id":"switch","error":"Server not found: x"}})", refused);
    CHECK(!refused.Switched);
    CHECK_EQ(std::wstring(L"Server not found: x"), refused.Refused);
    // One that cannot tell has said all it will.
    Control::ServersAnswer(R"({"type":"control_response","response":{"subtype":"error","request_id":"servers","error":"Unknown subtype"}})", refused);
    CHECK(refused.Told && !refused.Starting && !refused.More && refused.All.empty());
}

TEST(Control_AChoreMayOnlyRunGitAndRead)
{
    auto arguments = Control::ChoreArguments(L"about", L"sonnet", L"low");
    auto after = [&](wchar_t const* name)
    {
        auto at = std::find(arguments.begin(), arguments.end(), name);
        return at != arguments.end() && at + 1 != arguments.end() ? *(at + 1) : std::wstring();
    };
    CHECK_EQ(std::wstring(L"dontAsk"), after(L"--permission-mode"));
    CHECK_EQ(std::wstring(L"Bash(git:*),Read,Grep,Glob"), after(L"--allowedTools"));
    CHECK_EQ(std::wstring(L"about"), after(L"--append-system-prompt"));
    CHECK_EQ(std::wstring(L"sonnet"), after(L"--model"));
    CHECK_EQ(std::wstring(L"low"), after(L"--effort"));
    // The model's own effort: none is given.
    auto own = Control::ChoreArguments(L"about", L"opus", L"");
    CHECK(std::find(own.begin(), own.end(), L"--effort") == own.end());
    for (auto kept : { L"--no-session-persistence", L"--strict-mcp-config" })
        CHECK(std::find(arguments.begin(), arguments.end(), kept) != arguments.end());
    // Nobody is there to be asked, and nothing is let through unasked.
    for (auto never : { L"--permission-prompt-tool", L"--allow-dangerously-skip-permissions", L"--dangerously-skip-permissions", L"--resume" })
        CHECK(std::find(arguments.begin(), arguments.end(), never) == arguments.end());
}

TEST(Control_WhatAChoreSays)
{
    auto parts = Control::ReadChore(R"({"type":"assistant","message":{"content":[{"type":"thinking","thinking":"hm"},)"
                                    R"({"type":"tool_use","name":"Bash","input":{"command":"git status","description":"Show status"}},)"
                                    R"({"type":"text","text":"Committed."}]}})");
    CHECK_EQ(size_t(2), parts.size());
    CHECK_EQ(std::wstring(L"Show status"), parts[0].Step);
    CHECK_EQ(std::wstring(L"git status"), parts[0].Command);
    CHECK_EQ(std::wstring(L"Committed."), parts[1].Text);
    CHECK(!parts[1].Over);

    // Its last words are there already.
    auto done = Control::ReadChore(R"({"type":"result","subtype":"success","is_error":false,"result":"Committed."})");
    CHECK_EQ(size_t(1), done.size());
    CHECK(done[0].Over && !done[0].Failed && done[0].Text.empty());
    auto failed = Control::ReadChore(R"({"type":"result","subtype":"error_during_execution","is_error":true,"result":"No credit."})");
    CHECK(failed[0].Over && failed[0].Failed);
    CHECK_EQ(std::wstring(L"No credit."), failed[0].Text);

    auto moved = Control::ReadChore(R"({"type":"assistant","message":{"content":[{"type":"tool_use","name":"Bash","input":{"command":"cd \"C:/a b\" && git log -3"}}]}})");
    CHECK_EQ(std::wstring(L"git log -3"), moved[0].Command);

    CHECK(Control::ReadChore(R"({"type":"system","subtype":"init"})").empty());
    CHECK(Control::ReadChore("not json").empty());
}

TEST(Control_ClaudeIsToldToSuggestWithoutATerminal)
{
    Agentur::Core::Agents::Claude::Session session([](std::string const&) { return true; });
    auto launch = Agentur::Core::Agents::Of(L"claude").Start(session, L"");
    auto has = [&](wchar_t const* name)
    {
        return std::any_of(launch.Environment.begin(), launch.Environment.end(), [&](auto const& each) { return each.first == name && each.second == L"1"; });
    };
    CHECK(has(Control::TaskListVariable));
    CHECK(has(Control::SuggestionVariable));
}

TEST(Agents_ANewConversationGetsOneThatIsThere)
{
    namespace Agents = Agentur::Core::Agents;
    auto with = [](std::wstring_view last, std::map<std::wstring, bool> const& known)
    {
        return Agents::Preferred(last, [&](std::wstring const& id) -> std::optional<bool>
        {
            auto found = known.find(id);
            return found == known.end() ? std::nullopt : std::optional(found->second);
        });
    };
    CHECK_EQ(std::wstring(L"copilot"), with(L"copilot", { { L"claude", true }, { L"copilot", true } }));
    CHECK_EQ(std::wstring(L"opencode"), with(L"", { { L"claude", false }, { L"copilot", false }, { L"opencode", true } }));
    CHECK_EQ(std::wstring(L"claude"), with(L"copilot", { { L"claude", true }, { L"copilot", false } }));
    // Not while it is looked for, and not when there is no other.
    CHECK_EQ(std::wstring(L"copilot"), with(L"copilot", { { L"claude", true } }));
    CHECK_EQ(std::wstring(L"copilot"), with(L"copilot", { { L"claude", false }, { L"copilot", false } }));
}
