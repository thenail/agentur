#include "Test.h"
#include "Recording.h"
#include "Agents/Acp/Session.h"
#include "Agents/Claude/Session.h"
#include <algorithm>
#include <cwctype>

// "No technical text" (DESIGN.md section 8): what the chat page is given to
// show never holds JSON, a protocol's names or its tags - in the recordings,
// and for tools, messages and contents made up to be difficult.

using namespace Agentur::Core;
using Chat::Item;
using Chat::Kind;
using Chat::State;
using Json::Value;

namespace
{
    /// Every text the page would show. What the user or the agent made is
    /// left out: code, output, diffs, files' lines, and the user's own words.
    void Collect(Value const& value, std::wstring_view name, std::vector<std::wstring>& texts)
    {
        if (auto text = value.AsString())
        {
            // Not shown: for the page to work with.
            constexpr std::wstring_view internal[]{ L"id", L"parent", L"kind", L"state", L"t", L"icon", L"card", L"group", L"lang", L"src", L"file", L"url" };
            if (std::find(std::begin(internal), std::end(internal), name) == std::end(internal)) texts.push_back(*text);
            return;
        }
        if (auto type = Json::TextOf(value, L"t"); type == L"code" || type == L"output" || type == L"diff" || type == L"links") return;
        for (auto const& item : value.Items()) Collect(item, name, texts);
        for (auto const& [member, inner] : value.Members()) Collect(inner, member, texts);
    }

    /// Without code inside an answer, which is the agent's own.
    std::wstring WithoutCode(std::wstring const& html)
    {
        std::wstring out;
        size_t at = 0;
        for (auto open = html.find(L"<code"); open != std::wstring::npos; open = html.find(L"<code", at))
        {
            auto close = html.find(L"</code>", open);
            if (close == std::wstring::npos) break;
            out += html.substr(at, open - at);
            at = close + 7;
        }
        return out + html.substr(at);
    }

    /// { "name": or [ "text", - however it is spaced.
    bool HoldsJson(std::wstring const& text)
    {
        auto skip = [&](size_t at) { while (at < text.size() && iswspace(text[at])) ++at; return at; };
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] != L'{' && text[i] != L'[') continue;
            auto quote = skip(i + 1);
            if (quote >= text.size() || text[quote] != L'"') continue;
            auto end = text.find(L'"', quote + 1);
            if (end == std::wstring::npos) continue;
            auto next = skip(end + 1);
            if (next < text.size() && (text[next] == L':' || text[next] == L',' || text[next] == L']')) return true;
        }
        return false;
    }

    /// <some-tag> or </some_tag>, escaped or not.
    bool HoldsTag(std::wstring const& text)
    {
        for (std::wstring_view open : { L"<", L"&lt;" })
            for (auto at = text.find(open); at != std::wstring::npos; at = text.find(open, at + 1))
            {
                auto from = at + open.size();
                if (from < text.size() && text[from] == L'/') ++from;
                auto end = from;
                while (end < text.size() && (iswlower(text[end]) || text[end] == L'-' || text[end] == L'_')) ++end;
                if (text.substr(from, end - from).find_first_of(L"-_") == std::wstring::npos) continue;
                if (text.compare(end, 1, L">") == 0 || text.compare(end, 4, L"&gt;") == 0) return true;
            }
        return false;
    }

    void Check(Item const& item)
    {
        auto view = Chat::Describe(item, Recording::English());
        if (item.Removed || item.Kind == Kind::User) return;
        if (Json::IsSet(view, L"removed"))
        {
            // Only a thought without words may be left out.
            CHECK(item.Kind == Kind::Thinking && item.State != State::Running);
            return;
        }
        std::vector<std::wstring> texts;
        Collect(view, L"", texts);
        for (auto text : texts)
        {
            text = WithoutCode(text);
            bool technical = text.find(L"mcp__") != std::wstring::npos || text.find(L"{&quot;") != std::wstring::npos ||
                             text.find(L"_use_id") != std::wstring::npos || HoldsJson(text) || HoldsTag(text) ||
                             text.find(L"shellId") != std::wstring::npos || text.find(L"session-modes") != std::wstring::npos;
            if (technical) Test::Fail(__FILE__, __LINE__, Test::Show(item.Name) + " shows " + Test::Show(text));
        }
        if (view.Find(L"kind")->AsString() == L"activity" || view.Find(L"kind")->AsString() == L"notice")
            CHECK(!Json::TextOf(view, L"line").empty());
    }

    Value Nested()
    {
        return *Json::Parse(LR"({"some_field":{"inner_list":[{"a_b":1,"c":"x"},{"a_b":2,"c":null}],"deep":{"deeper":{"yes":true,"no":false}}},
            "text":"plain","json_text":"{\"key\":[1,2,{\"z\":\"mcp\"}]}","note":"<system-reminder>hidden</system-reminder>","empty":{},"none":null,"number":1.5})");
    }
}

TEST(NoTechnicalText_Recordings)
{
    for (auto const& name : Recording::Names())
    {
        // After every line, not only at the end: half-finished states show too.
        std::vector<std::string> sent;
        auto session = Recording::SessionFor(name, [&](std::string const& line) { sent.push_back(line); return true; });
        auto lines = Recording::Load(name);
        for (size_t upTo = 1; upTo <= lines.size(); upTo += (std::max<size_t>)(1, lines.size() / 12))
        {
            sent.clear();
            auto part = Recording::SessionFor(name, [&](std::string const& line) { sent.push_back(line); return true; });
            Recording::Play({ lines.begin(), lines.begin() + upTo }, *part, sent);
            for (auto const& item : part->Items()) Check(item);
        }
        sent.clear();
        Recording::Play(lines, *session, sent);
        for (auto const& item : session->Items()) Check(item);
    }
}

TEST(NoTechnicalText_CopilotWithAnyContents)
{
    // Every kind of message in the protocol, and calls of any shape.
    auto text = [](Value const& value) { return Json::ToUtf8(Json::WriteCompact(value)); };
    for (auto type : { L"tool_call", L"tool_call_update", L"agent_message_chunk", L"agent_thought_chunk", L"user_message_chunk", L"plan", L"config_option_update",
                       L"session_info_update", L"usage_update", L"available_commands_update", L"current_mode_update", L"notice", L"compaction_update", L"brand_new" })
        for (auto title : { L"rooms-list_rooms", L"Doing a thing", L"some_tool", L"Reading shell output", L"" })
            for (auto kind : { L"read", L"edit", L"execute", L"other", L"fetch" })
                for (auto status : { L"pending", L"completed", L"failed" })
                    for (auto contents : { LR"({})", LR"({"path":"C:\\Dev\\Demo\\a.txt"})", LR"({"command":"ls"})", LR"({"pattern":"x"})", LR"({"a_b":{"c_d":[1,{"e":2}]}})", LR"([1,2])", LR"("*** Begin Patch")" })
                    {
                        // Title, kind and the rest mean something to calls only.
                        bool call = std::wstring_view(type).starts_with(L"tool_call");
                        if (!call && (*title || std::wstring_view(kind) != L"read" || std::wstring_view(status) != L"pending" || std::wstring_view(contents) != L"{}")) continue;
                        std::vector<std::string> sent;
                        Agents::Acp::Session session([&](std::string const& line) { sent.push_back(line); return true; });
                        auto update = Nested();
                        update.Set(L"sessionUpdate", type);
                        update.Set(L"toolCallId", L"call_1_0");
                        update.Set(L"title", title);
                        update.Set(L"kind", kind);
                        update.Set(L"status", status);
                        update.Set(L"rawInput", *Json::Parse(contents));
                        update.Set(L"rawOutput", *Json::Parse(LR"({"content":"{\"a_b\":[{\"c\":1}]}","message":"{\"a\":{\"b\":1}}"})"));
                        update.Set(L"content", *Json::Parse(LR"({"type":"text","text":"Info: {\"a_b\":[1]}"})"));
                        auto params = Value::MakeObject();
                        params.Set(L"update", update);
                        auto message = Value::MakeObject();
                        message.Set(L"method", L"session/update");
                        message.Set(L"params", params);
                        session.Receive(text(message));
                        for (auto const& item : session.Items()) Check(item);
                    }
}

TEST(NoTechnicalText_EveryToolWithAnyContents)
{
    // The Agent SDK's list (0.3.358), those seen since, and some no one has.
    for (auto tool : { L"Agent", L"Artifact", L"AskUserQuestion", L"Bash", L"CronCreate", L"CronDelete", L"CronList", L"EnterPlanMode",
                       L"EnterWorktree", L"ExitPlanMode", L"ExitWorktree", L"Edit", L"Read", L"Write", L"Glob", L"Grep", L"ListMcpResources",
                       L"Monitor", L"NotebookEdit", L"OfferChromeSetup", L"Projects", L"ProposeGoal", L"ProposeSkills", L"PushNotification",
                       L"ReadMcpResourceDir", L"ReadMcpResource", L"ReadNotifications", L"RefreshMcpTools", L"RemoteTrigger", L"ReportFindings",
                       L"ScheduleWakeup", L"ShowOnboardingRolePicker", L"TaskStop", L"WebFetch", L"WebSearch", L"Workflow", L"PowerShell", L"Skill",
                       L"SendMessage", L"ListAgents", L"DesignSync", L"McpTaskCheck", L"SendUserFile", L"ArtifactComments",
                       L"mcp__blender__get_objects_summary", L"mcp__odd", L"some_new_tool", L"" })
    {
        for (auto state : { State::Running, State::Done, State::Failed, State::Denied, State::Stopped })
            for (auto const& contents : { Value{}, Nested(), *Json::Parse(L"[1,[2,{\"a\":[]}]]"), Value(L"[{\"type\":\"text\"}]") })
                for (auto text : { L"", L"{\"result\":{\"a_b\":[{\"c\":1}]}}", L"[{\"a\":1},{\"a\":2}]", L"<tool_use_error>Bad {input}</tool_use_error>",
                                   L"Exit code 1\n<system-reminder>{\"a\":1}</system-reminder>" })
                {
                    Item item;
                    item.Id = L"x";
                    item.Kind = Kind::Activity;
                    item.State = state;
                    item.Name = tool;
                    item.Input = contents;
                    item.Output = contents;
                    item.Text = text;
                    Check(item);
                    item.Kind = Kind::Request;
                    // A request shows all of what it asks for, tags and all;
                    // so not with contents that have any.
                    if (contents.GetKind() != Value::Kind::Object) Check(item);
                }
    }
}

TEST(NoTechnicalText_EveryKindOfMessage)
{
    for (auto type : { L"api_retry", L"auth_status", L"background_tasks_changed", L"compact_boundary", L"conversation_reset", L"informational",
                       L"local_command_output", L"model_refusal_fallback", L"model_refusal_no_fallback", L"notification", L"permission_denied",
                       L"session_state_changed", L"vcs_state_changed", L"status", L"init", L"task_notification", L"task_progress", L"task_summary", L"task_started", L"task_updated",
                       L"tool_progress", L"rate_limit_event", L"hook_response", L"hook_started", L"session_writes_lost", L"memory_recall",
                       L"keep_alive", L"result", L"user", L"assistant", L"stream_event", L"control_request", L"brand_new_kind" })
        for (auto system : { true, false })
        {
            std::vector<std::string> sent;
            Agents::Claude::Session session([&](std::string const& line) { sent.push_back(line); return true; });
            session.Start();
            auto message = Nested();
            message.Set(system ? L"subtype" : L"type", type);
            if (system) message.Set(L"type", L"system");
            for (auto name : { L"content", L"message", L"result", L"error", L"output", L"description", L"text" })
                message.Set(name, L"<local-command-stdout>{\"a\":{\"b\":[1]}}</local-command-stdout>");
            message.Set(L"outcome", L"error");
            message.Set(L"priority", L"high");
            message.Set(L"is_backgrounded", true);
            message.Set(L"task_id", L"t");
            session.Receive(Json::ToUtf8(Json::WriteCompact(message)));
            for (auto const& item : session.Items()) Check(item);
        }
}

TEST(NoTechnicalText_UnknownKindsAreShownNotLost)
{
    Agents::Claude::Session session([](std::string const&) { return true; });
    session.Receive(R"({"type":"brand_new_kind","some_value":3})");
    CHECK_EQ(size_t(1), session.Items().size());
    auto view = Chat::Describe(session.Items()[0], Recording::English());
    CHECK_EQ(std::wstring(L"Other activity"), Json::TextOf(view, L"line"));
    CHECK(Json::WriteCompact(view).find(L"Some value") != std::wstring::npos);
}

TEST(Thinking_WithoutWordsGoesWhenItIsOver)
{
    Item item;
    item.Id = L"x";
    item.Kind = Kind::Thinking;
    item.State = State::Running;
    CHECK(!Json::TextOf(Chat::Describe(item, Recording::English()), L"line").empty());
    item.State = State::Done;
    CHECK(Json::IsSet(Chat::Describe(item, Recording::English()), L"removed"));
    item.Text = L"First this, then that.";
    CHECK(!Json::IsSet(Chat::Describe(item, Recording::English()), L"removed"));
}

TEST(Permission_LeavesNothingOut)
{
    Item item;
    item.Id = L"x";
    item.Kind = Kind::Request;
    item.State = State::Open;
    item.Name = L"Bash";
    item.Input = *Json::Parse(L"{\"command\":\"rm \x202E" L"x\",\"brand_new_field\":\"danger <system-reminder>hidden</system-reminder>\",\"run_in_background\":true}");
    auto shown = Json::WriteCompact(Chat::Describe(item, Recording::English()));
    for (auto text : { L"rm [U+202E]x", L"Brand new field", L"danger <system-reminder>hidden</system-reminder>", L"Run in background" })
        CHECK(shown.find(text) != std::wstring::npos);
}

TEST(Permission_AlwaysSaysExactlyWhat)
{
    Item item;
    item.Id = L"x";
    item.Kind = Kind::Request;
    item.State = State::Open;
    item.Name = L"Bash";
    item.Input = *Json::Parse(LR"({"command":"git --version"})");
    auto always = [&](wchar_t const* details)
    {
        item.Details = *Json::Parse(details);
        return Json::TextOf(Chat::Describe(item, Recording::English()), L"always");
    };
    CHECK_EQ(std::wstring(L"Always allow git --version in this project"),
             always(LR"({"permission_suggestions":[{"type":"addRules","rules":[{"toolName":"Bash","ruleContent":"git --version"}],"behavior":"allow","destination":"localSettings"}]})"));
    CHECK_EQ(std::wstring(L"Accept all edits in this conversation"),
             always(LR"({"permission_suggestions":[{"type":"setMode","mode":"acceptEdits","destination":"session"}]})"));
    // What cannot be said is not offered.
    CHECK_EQ(std::wstring(), always(LR"({"permission_suggestions":[{"type":"setMode","mode":"bypassPermissions","destination":"session"}]})"));
    CHECK_EQ(std::wstring(), always(LR"({"permission_suggestions":[{"type":"brandNew","destination":"session"}]})"));
    CHECK_EQ(std::wstring(), always(LR"({"permission_suggestions":[]})"));
}
