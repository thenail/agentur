#include "Test.h"
#include "Agents/Claude/Control.h"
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
