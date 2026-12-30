#include "Test.h"
#include "Recording.h"
#include "Agents/Agent.h"
#include "Agents/Claude/Session.h"
#include "Chat/Progress.h"
#include <algorithm>
#include <memory>

using namespace Agentur::Core;
using Chat::Item;
using Chat::Kind;
using Chat::State;
using Json::TextOf;
using Json::Value;
using Session = Agents::Claude::Session;

namespace
{
    struct Played
    {
        std::vector<std::string> Sent;
        std::unique_ptr<Agents::Session> Of = std::make_unique<Session>([this](std::string const& line) { Sent.push_back(line); return true; },
                                                               [] { return 1000.0; });

        std::vector<Item> All(Kind kind, std::wstring const& name = {}) const
        {
            std::vector<Item> found;
            for (auto const& item : Of->Items())
                if (item.Kind == kind && !item.Removed && (name.empty() || item.Name == name)) found.push_back(item);
            return found;
        }
        void Say(std::string const& line) { Of->Receive(line); }
        Value Last() const { return *Json::Parse(Json::FromUtf8(Sent.back())); }
    };

    std::unique_ptr<Played> Play(std::wstring const& name)
    {
        auto played = std::make_unique<Played>();
        if (name.find(L'/') != std::wstring::npos)
            played->Of = Recording::SessionFor(name, [raw = played.get()](std::string const& line) { raw->Sent.push_back(line); return true; });
        Recording::Play(Recording::Load(name), *played->Of, played->Sent);
        return played;
    }

    /// A session past its handshake, with one turn running.
    std::unique_ptr<Played> Working()
    {
        auto played = std::make_unique<Played>();
        played->Of->Start();
        auto id = Json::ToUtf8(TextOf(played->Last(), L"request_id"));
        played->Say(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + id + R"(","response":{"models":[],"commands":[]}}})");
        played->Of->Say(L"go");
        return played;
    }

    Value Choice(wchar_t const* choice)
    {
        auto answer = Value::MakeObject();
        answer.Set(L"choice", choice);
        return answer;
    }
}

TEST(Session_EveryRecordingEndsQuiet)
{
    for (auto const& name : Recording::Names())
    {
        auto played = Play(name);
        CHECK(played->Of->Ready());
        CHECK(!played->Of->Working());
        CHECK(!played->Of->Waiting());
        CHECK(!played->Of->HasTasks());
        CHECK(!played->Of->Id().empty());
        for (auto const& item : played->Of->Items()) CHECK(item.State != State::Running && item.State != State::Open);
        // Nothing in them is of a kind the session does not know.
        CHECK(played->All(Kind::Notice, L"other").empty());
        CHECK_EQ(size_t(name == L"copilot/error"), played->All(Kind::Notice, L"failed").size());
    }
}

TEST(Session_Work)
{
    auto played = Play(L"work");
    CHECK_EQ(size_t(1), played->All(Kind::User).size());
    CHECK_EQ(size_t(1), played->All(Kind::Activity, L"Edit").size());
    auto commands = played->All(Kind::Activity, L"Bash");
    CHECK_EQ(size_t(2), commands.size());
    CHECK(commands[0].State == State::Done && commands[1].State == State::Failed);
    CHECK_EQ(size_t(3), played->All(Kind::Request).size());
    // Streamed answers and the whole ones after them are the same item.
    std::vector<std::wstring> texts;
    for (auto const& answer : played->All(Kind::Answer))
    {
        CHECK(std::find(texts.begin(), texts.end(), answer.Text) == texts.end());
        texts.push_back(answer.Text);
    }
    CHECK(texts.back().starts_with(L"## "));
}

TEST(Session_StoppingIsNotFailing)
{
    auto played = Play(L"stop");
    CHECK_EQ(size_t(1), played->All(Kind::Notice, L"stopped").size());
    CHECK_EQ(size_t(1), played->All(Kind::Notice).size());
    CHECK_EQ(std::wstring(L"hello"), played->All(Kind::Answer).back().Text);
}

TEST(Session_BackgroundTaskAndSubAgent)
{
    auto played = Play(L"background");
    auto tasks = played->All(Kind::Task);
    CHECK_EQ(size_t(1), tasks.size());
    CHECK(tasks[0].State == State::Done);
    auto agent = played->All(Kind::Activity, L"Agent");
    CHECK_EQ(size_t(1), agent.size());
    int inside = 0;
    for (auto const& item : played->Of->Items()) inside += item.Parent == agent[0].Id;
    CHECK(inside >= 1);
}

TEST(Session_SubAgentsAreCounted)
{
    auto count = [](Played const& played)
    {
        std::vector<Item const*> all;
        for (auto const& item : played.Of->Items()) all.push_back(&item);
        return Chat::SubAgentsOf(all, Recording::English());
    };
    // Stopped while its sub-agent works: the command in the background is not one.
    auto lines = Recording::Load(L"background");
    auto over = std::find_if(lines.begin(), lines.end(), [](Recording::Line const& line)
    {
        auto patch = line.Message.Find(L"patch");
        return TextOf(line.Message, L"subtype") == L"task_updated" && patch && TextOf(*patch, L"status") == L"completed";
    });
    CHECK(over != lines.end());
    lines.erase(over, lines.end());
    Played working;
    Recording::Play(lines, *working.Of, working.Sent);
    CHECK_EQ(size_t(1), working.All(Kind::Task).size());
    auto agents = count(working);
    CHECK_EQ(size_t(1), agents.size());
    CHECK(agents[0].Running() && !agents[0].Background);
    CHECK_EQ(std::wstring(L"Answer 2+2 via echo"), agents[0].Name);
    CHECK_EQ(std::wstring(L"Running Echo 4 to confirm the answer"), agents[0].Doing);
    CHECK_EQ(1, agents[0].Steps);
    // When it is over, it is still in the list of the turn, but not at work.
    agents = count(*Play(L"background"));
    CHECK_EQ(size_t(1), agents.size());
    CHECK(agents[0].State == State::Done && agents[0].Doing.empty());
}

TEST(Session_ContinuingByItselfSaysWhy)
{
    auto played = Play(L"background");
    auto notices = played->All(Kind::Notice, L"continued");
    CHECK_EQ(size_t(1), notices.size());
    CHECK_EQ(std::wstring(L"Print six ticks with one-second pauses"), TextOf(notices[0].Input, L"task"));
    CHECK(Play(L"work")->All(Kind::Notice, L"continued").empty());
}

namespace
{
    int Count(Played const& played, std::string_view what)
    {
        return static_cast<int>(std::count_if(played.Sent.begin(), played.Sent.end(), [&](auto const& s) { return s.find(what) != std::string::npos; }));
    }
    std::string Ready(Played const& played)
    {
        auto id = Json::ToUtf8(TextOf(played.Last(), L"request_id"));
        return R"({"type":"control_response","response":{"subtype":"success","request_id":")" + id +
               R"(","response":{"commands":[],"models":[{"value":"a","supportsEffort":true,"supportedEffortLevels":["low","high"]},{"value":"b"}]}}})";
    }
}

TEST(Session_WhatIsChosenWhileStartingIsSent)
{
    Played played;
    played.Of->Start();
    auto ready = Ready(played);
    played.Of->SetModel(L"a");
    played.Of->SetEffort(L"high");
    played.Of->SetMode(L"plan");
    played.Of->Say(L"go");
    CHECK_EQ(size_t(1), played.Sent.size());
    played.Say(ready);
    CHECK_EQ(1, Count(played, "\"set_model\""));
    CHECK_EQ(1, Count(played, "\"effortLevel\":\"high\""));
    CHECK_EQ(1, Count(played, "\"set_permission_mode\""));
    // And before the message they are for.
    CHECK_EQ(std::wstring(L"user"), TextOf(played.Last(), L"type"));
}

TEST(Session_TheModeIsWhatTheAgentSaysItIs)
{
    Played played;
    played.Of->Start();
    played.Say(Ready(played));
    auto modes = played.Of->Modes();
    CHECK(std::find(modes.begin(), modes.end(), Agents::Mode{ L"bypassPermissions", {} }) != modes.end());
    // Those that can be chosen before it runs are there when it does.
    CHECK(!Agents::Of(L"claude").Modes.empty());
    for (auto const& mode : Agents::Of(L"claude").Modes) CHECK(std::find(modes.begin(), modes.end(), Agents::Mode{ mode, {} }) != modes.end());
    auto answer = [&](std::wstring const& id, std::string const& rest)
    { played.Say(R"({"type":"control_response","response":{"request_id":")" + Json::ToUtf8(id) + R"(",)" + rest + "}}"); };

    // At once, also while it works.
    played.Of->Say(L"go");
    played.Of->SetMode(L"acceptEdits");
    CHECK_EQ(1, Count(played, "\"set_permission_mode\""));
    auto first = TextOf(played.Last(), L"request_id");
    played.Of->SetMode(L"plan");
    auto second = TextOf(played.Last(), L"request_id");
    // The answer to the first does not undo the second.
    answer(first, R"("subtype":"success","response":{"mode":"acceptEdits"})");
    played.Say(R"({"type":"system","subtype":"status","permissionMode":"acceptEdits"})");
    CHECK_EQ(std::wstring(L"plan"), played.Of->Mode());
    // Refused: it is as it was.
    answer(second, R"("subtype":"error","error":"not here")");
    CHECK_EQ(std::wstring(L"acceptEdits"), played.Of->Mode());
    played.Say(R"({"type":"system","subtype":"status","permissionMode":"default"})");
    CHECK_EQ(std::wstring(L"default"), played.Of->Mode());
}

TEST(Session_ModelAndEffortWaitForTheTurn)
{
    Played played;
    played.Of->Start();
    played.Say(Ready(played));
    played.Of->SetModel(L"a");
    played.Of->SetEffort(L"high");
    CHECK_EQ(1, Count(played, "\"effortLevel\":\"high\""));
    played.Of->Say(L"go");
    // b has no levels.
    played.Of->SetModel(L"b");
    CHECK_EQ(1, Count(played, "\"set_model\""));
    CHECK(played.Of->Effort().empty());
    played.Say(R"({"type":"result","subtype":"success","result":"ok"})");
    CHECK_EQ(2, Count(played, "\"set_model\""));
    CHECK_EQ(1, Count(played, "\"effortLevel\":null"));
}

TEST(Session_LostWorkIsNamed)
{
    auto played = Working();
    played->Say(R"({"type":"system","subtype":"task_started","task_id":"t","description":"Dev server","is_backgrounded":true})");
    played->Say(R"({"type":"result","subtype":"success","result":"ok"})");
    CHECK(played->Of->HasWork());
    played->Of->Ended({});
    CHECK(!played->Of->HasWork());
    auto lost = played->All(Kind::Notice, L"lost");
    CHECK_EQ(size_t(1), lost.size());
    CHECK_EQ(std::wstring(L"Ended together with Claude Code: Dev server"), TextOf(Chat::Describe(lost[0], Recording::English()), L"line"));
}

TEST(Session_TaskSummaryIsProgress)
{
    auto played = Working();
    played->Say(R"({"type":"assistant","message":{"id":"m","content":[{"type":"tool_use","id":"a1","name":"Agent","input":{"description":"Look"}}]}})");
    played->Say(R"({"type":"system","subtype":"task_summary","task_id":"t","tool_use_id":"a1","detail":"Searching for 0,5 m","written_at":"2026-12-29T17:41:44.012Z"})");
    // No card of its own: what it says is on the line of the call.
    CHECK(played->All(Kind::Notice, L"other").empty());
    auto call = std::find_if(played->Of->Items().begin(), played->Of->Items().end(), [](Item const& item) { return item.Id == L"a1"; });
    CHECK(call != played->Of->Items().end());
    CHECK_EQ(std::wstring(L"Searching for 0,5 m"), TextOf(call->Details, L"progress"));
}

TEST(Session_TaskListIsOneItem)
{
    auto played = Play(L"tasks");
    // As it is now, and where the turn shows it.
    auto lists = played->All(Kind::Todo);
    CHECK_EQ(size_t(2), lists.size());
    CHECK(lists[0].Id == Chat::TodoNow && lists[1].Id.starts_with(L"todo:"));
    CHECK_EQ(size_t(3), lists[1].Input.Items().size());
    CHECK_EQ(size_t(3), lists[0].Input.Items().size());
    CHECK_EQ(std::wstring(L"Read the notes"), TextOf(lists[0].Input.Items()[0], L"content"));
    CHECK(played->All(Kind::Activity).empty());
}

TEST(Session_TaskListOfTheOtherKind)
{
    // TaskCreate and TaskUpdate: in the SDK's types, not offered by the
    // version recorded.
    auto played = Working();
    played->Say(R"({"type":"assistant","message":{"id":"m","content":[{"type":"tool_use","id":"t1","name":"TaskCreate","input":{"subject":"One","description":"d"}}]}})");
    played->Say(R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":"ok"}]},"tool_use_result":{"task":{"id":"7","subject":"One"}}})");
    played->Say(R"({"type":"assistant","message":{"id":"m","content":[{"type":"tool_use","id":"t2","name":"TaskUpdate","input":{"taskId":"7","status":"completed"}}]}})");
    auto lists = played->All(Kind::Todo);
    CHECK_EQ(size_t(2), lists.size());
    CHECK_EQ(std::wstring(L"completed"), TextOf(lists[0].Input.Items()[0], L"status"));
    CHECK_EQ(std::wstring(L"todo:t1"), lists[1].Id);
    auto view = Chat::Describe(lists[1], Recording::English());
    CHECK_EQ(std::wstring(L"Task list: 1 of 1 done"), TextOf(view, L"line"));
    CHECK_EQ(std::wstring(L"done"), TextOf(view, L"state"));

    // The next turn goes on with it on a line of its own, and the one before stays as it was.
    played->Of->Say(L"And two");
    played->Say(R"({"type":"assistant","message":{"id":"n","content":[{"type":"tool_use","id":"t3","name":"TaskUpdate","input":{"taskId":"7","status":"in_progress","activeForm":"Doing one"}}]}})");
    lists = played->All(Kind::Todo);
    CHECK_EQ(size_t(3), lists.size());
    CHECK_EQ(std::wstring(L"in_progress"), TextOf(lists[0].Input.Items()[0], L"status"));
    CHECK_EQ(std::wstring(L"completed"), TextOf(lists[1].Input.Items()[0], L"status"));
    CHECK_EQ(std::wstring(L"todo:t3"), lists[2].Id);
    view = Chat::Describe(lists[2], Recording::English());
    CHECK_EQ(std::wstring(L"Task list: 0 of 1 done"), TextOf(view, L"line"));
    CHECK_EQ(std::wstring(L"Doing one"), TextOf(view, L"about"));
    // Of one that is not known nothing can be told.
    played->Say(R"({"type":"assistant","message":{"id":"n","content":[{"type":"tool_use","id":"t4","name":"TaskUpdate","input":{"taskId":"99","status":"completed"}}]}})");
    CHECK_EQ(std::wstring(L"in_progress"), TextOf(played->All(Kind::Todo)[2].Input.Items()[0], L"status"));
}

TEST(Session_SaysNothingBeforeItIsReady)
{
    Played played;
    played.Of->Start();
    played.Of->Say(L"early");
    CHECK_EQ(size_t(1), played.Sent.size());
    auto id = Json::ToUtf8(TextOf(played.Last(), L"request_id"));
    played.Say(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + id + R"(","response":{}}})");
    CHECK_EQ(std::string(R"({"type":"user","message":{"role":"user","content":"early"}})"), played.Sent.back());
}

TEST(Session_AlwaysSendsBackWhatWasSuggested)
{
    auto played = Working();
    played->Say(R"({"type":"control_request","request_id":"q","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":"t","input":{"command":"ls"},"permission_suggestions":[{"type":"addRules","rules":[{"toolName":"Bash","ruleContent":"ls"}],"behavior":"allow","destination":"localSettings"}]}})");
    CHECK(played->Of->Waiting());
    CHECK(!played->Of->Answer(L"request:q", Choice(L"whatever")));
    CHECK(played->Of->Waiting());
    CHECK(played->Of->Answer(L"request:q", Choice(L"always")));
    auto response = *played->Last().Find(L"response")->Find(L"response");
    CHECK_EQ(std::wstring(L"allow"), TextOf(response, L"behavior"));
    CHECK_EQ(std::wstring(L"ls"), TextOf(*response.Find(L"updatedInput"), L"command"));
    CHECK_EQ(size_t(1), response.Find(L"updatedPermissions")->Items().size());
    // Once.
    CHECK(!played->Of->Answer(L"request:q", Choice(L"allow")));
}

TEST(Session_WithdrawnRequestCannotBeAnswered)
{
    auto played = Working();
    played->Say(R"({"type":"control_request","request_id":"q","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":"t","input":{"command":"ls"}}})");
    played->Say(R"({"type":"control_cancel_request","request_id":"q"})");
    auto sent = played->Sent.size();
    CHECK(!played->Of->Answer(L"request:q", Choice(L"allow")));
    CHECK_EQ(sent, played->Sent.size());
    CHECK(played->All(Kind::Request)[0].State == State::Withdrawn);
}

TEST(Session_QuestionsNeedEveryAnswer)
{
    auto played = Working();
    played->Say(R"({"type":"control_request","request_id":"q","request":{"subtype":"can_use_tool","tool_name":"AskUserQuestion","tool_use_id":"t","input":{"questions":[{"question":"A?","header":"A","options":[{"label":"x"},{"label":"y"}],"multiSelect":true},{"question":"B?","header":"B","options":[{"label":"z"}]}]}}})");
    CHECK(!played->Of->Answer(L"request:q", *Json::Parse(LR"({"answers":[{"chosen":["x"]}]})")));
    CHECK(!played->Of->Answer(L"request:q", *Json::Parse(LR"({"answers":[{"chosen":["x"]},{"chosen":[],"other":""}]})")));
    CHECK(played->Of->Answer(L"request:q", *Json::Parse(LR"({"answers":[{"chosen":["x","y"]},{"chosen":[],"other":"mine"}]})")));
    auto answers = *played->Last().Find(L"response")->Find(L"response")->Find(L"updatedInput")->Find(L"answers");
    CHECK_EQ(std::wstring(L"x, y"), TextOf(answers, L"A?"));
    CHECK_EQ(std::wstring(L"mine"), TextOf(answers, L"B?"));
}

TEST(Session_EndingInTheMiddle)
{
    auto played = Working();
    played->Say(R"({"type":"control_request","request_id":"q","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":"t","input":{"command":"ls"}}})");
    played->Of->Ended(L"out of memory");
    CHECK(!played->Of->Working() && !played->Of->Waiting() && !played->Of->Ready());
    CHECK_EQ(size_t(1), played->All(Kind::Notice, L"ended").size());
}

TEST(Session_BrokenLinesDoNoHarm)
{
    auto played = Working();
    for (auto line : { "", "not json", "[]", "{}", R"({"type":5})", R"({"type":"assistant"})", R"({"type":"assistant","message":{"content":"x"}})",
                       R"({"type":"stream_event","event":{"type":"content_block_delta","index":-4,"delta":{"type":"text_delta","text":"x"}}})",
                       R"({"type":"stream_event","event":{"type":"content_block_start","index":2000000000,"content_block":{"type":"text"}}})",
                       R"({"type":"user","message":{"content":[{"type":"tool_result"}]}})", R"({"type":"control_request"})",
                       R"({"type":"control_response"})", R"({"type":"system","subtype":"task_updated"})" })
        played->Say(line);
    CHECK(played->Of->Working());
}

TEST(Session_ItemsSurviveTheLink)
{
    for (auto const& name : Recording::Names())
    {
        auto played = Play(name);
        for (auto const& item : played->Of->Items())
            CHECK_EQ(Json::WriteCompact(item.ToJson()), Json::WriteCompact(Item::FromJson(item.ToJson()).ToJson()));
    }
}

TEST(Session_ASubAgentsRequest)
{
    auto played = Working();
    auto ask = [&](char const* id, char const* call)
    {
        played->Say(std::string(R"({"type":"control_request","request_id":")") + id + R"(","request":{"subtype":"can_use_tool","tool_name":"Bash","tool_use_id":")" + call + R"(","input":{"command":"ls"}}})");
    };
    auto call = [&](char const* id, char const* parent)
    {
        played->Say(std::string(R"({"type":"assistant","parent_tool_use_id":")") + parent + R"(","message":{"id":"m)" + id + R"(","content":[{"type":"tool_use","id":")" + id + R"(","name":"Bash","input":{"command":"ls"}}]}})");
    };
    played->Say(R"({"type":"assistant","message":{"id":"m","content":[{"type":"tool_use","id":"agent","name":"Agent","input":{"description":"Look around","prompt":"p"}}]}})");
    call("t1", "agent");
    ask("q1", "t1");
    ask("main", "none");
    auto of = [&](wchar_t const* id) { for (auto const& item : played->Of->Items()) if (item.Id == id) return item; return Item{}; };
    CHECK_EQ(std::wstring(L"agent"), of(L"request:q1").Parent);
    CHECK(of(L"request:main").Parent.empty());
    // The turn is over: the main one's is withdrawn, and the other's waits.
    played->Say(R"({"type":"result","subtype":"success","result":""})");
    CHECK(!played->Of->Working() && played->Of->Waiting());
    CHECK(of(L"request:main").State == State::Withdrawn);
    CHECK(played->Of->Answer(L"request:q1", Choice(L"allow")));
    CHECK(!played->Of->Waiting());
    // And one that comes between turns does not begin one.
    call("t2", "agent");
    ask("q2", "t2");
    CHECK(!played->Of->Working() && played->Of->Waiting());
    CHECK(of(L"request:q2").Parent.empty());
    CHECK_EQ(std::wstring(L"Look around"), TextOf(of(L"request:q2").Details, L"who"));
    played->Of->Ended(L"");
    CHECK(!played->Of->Waiting());
}

TEST(Session_ServersWithoutConnection)
{
    auto played = Working();
    auto init = [&](std::string const& servers) { played->Say(R"({"type":"system","subtype":"init","session_id":"s","mcp_servers":[)" + servers + "]}"); };
    auto told = [&](wchar_t const* name) { return played->All(Kind::Notice, name); };
    init(R"({"name":"good","status":"connected"},{"name":"off","status":"disabled"})");
    CHECK(told(L"serverFailed").empty() && told(L"serverSignIn").empty());
    std::string bad = R"({"name":"broken-one","status":"failed"},{"name":"needs-key","status":"needs-auth"})";
    init(bad);
    init(bad);
    CHECK_EQ(size_t{ 1 }, told(L"serverFailed").size());
    CHECK_EQ(size_t{ 1 }, told(L"serverSignIn").size());
    auto names = told(L"serverFailed")[0].Input;
    CHECK(names.Find(L"servers") && names.Find(L"servers")->Items().size() == 1 && names.Find(L"servers")->Items()[0].AsString() == L"broken-one");
    // One that takes its time is asked about when the turn is over.
    init(bad + R"(,{"name":"slow","status":"pending"})");
    played->Say(R"({"type":"result","subtype":"success","result":""})");
    auto asked = played->Last();
    CHECK_EQ(std::wstring(L"mcp_status"), TextOf(*asked.Find(L"request"), L"subtype"));
    played->Say(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + Json::ToUtf8(TextOf(asked, L"request_id")) +
                R"(","response":{"mcpServers":[)" + bad + R"(,{"name":"slow","status":"failed","error":"Connection closed"}]}}})");
    CHECK_EQ(size_t{ 2 }, told(L"serverFailed").size());
    names = told(L"serverFailed")[1].Input;
    CHECK(names.Find(L"servers") && names.Find(L"servers")->Items().size() == 1 && names.Find(L"servers")->Items()[0].AsString() == L"slow");
    CHECK(!played->Of->Working());
}

TEST(Session_SuggestsWhatToSayNext)
{
    auto played = Working();
    played->Say(R"({"type":"result","subtype":"success","result":""})");
    CHECK(played->Of->Suggested().empty());
    played->Say(R"({"type":"prompt_suggestion","suggestion":"run the\ntests ","uuid":"u","session_id":"s"})");
    CHECK_EQ(std::wstring(L"run the tests"), played->Of->Suggested());
    CHECK(played->All(Kind::Notice, L"other").empty());
    // It is for that moment only.
    played->Of->Say(Agents::Message(L"No, commit"));
    played->Say(R"({"type":"result","subtype":"success","result":""})");
    CHECK(played->Of->Suggested().empty());
}

TEST(Session_AMessageIntoTheTurn)
{
    auto played = Working();
    CHECK(played->Of->CanGive());
    auto give = [&](wchar_t const* text)
    {
        played->Of->Give(Agents::Message(text));
        return Json::ToUtf8(TextOf(played->Last(), L"uuid"));
    };
    auto step = [&](std::string const& id, char const* state)
    { played->Say(R"({"type":"command_lifecycle","command_uuid":")" + id + R"(","state":")" + state + R"("})"); };
    auto init = [&] { played->Say(R"({"type":"system","subtype":"init","session_id":"s"})"); };
    auto over = [&] { played->Say(R"({"type":"result","subtype":"success","result":""})"); };

    // Read in the turn.
    auto id = give(L"And this");
    CHECK_EQ(size_t{ 36 }, id.size());
    for (auto state : { "queued", "started", "completed" }) step(id, state);
    CHECK(played->All(Kind::Notice).empty());
    CHECK_EQ(size_t{ 2 }, played->All(Kind::User).size());
    over();
    CHECK(!played->Of->CanGive());
    init();
    CHECK_EQ(size_t{ 1 }, played->All(Kind::Notice, L"continued").size());
    // Too late: it has a turn of its own, which is not the agent's idea.
    auto late = give(L"Late");
    step(late, "queued");
    over();
    step(late, "started");
    init();
    CHECK(played->Of->Working());
    CHECK_EQ(size_t{ 1 }, played->All(Kind::Notice, L"continued").size());
    step(late, "completed");

    // Stopped before it was read: it was never said.
    give(L"Never mind");
    played->Of->Stop();
    CHECK_EQ(std::wstring(L"interrupt"), TextOf(*played->Last().Find(L"request"), L"subtype"));
    auto cancel = *Json::Parse(Json::FromUtf8(played->Sent[played->Sent.size() - 2]));
    CHECK_EQ(std::wstring(L"cancel_async_message"), TextOf(*cancel.Find(L"request"), L"subtype"));
    CHECK(!played->Of->CanGive());
    CHECK(played->Of->TakeUnread().empty());
    played->Say(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + Json::ToUtf8(TextOf(cancel, L"request_id")) + R"(","response":{"cancelled":true}}})");
    auto unread = played->Of->TakeUnread();
    CHECK(unread.size() == 1 && unread[0].Text == L"Never mind");
    CHECK(played->Of->TakeUnread().empty());
    CHECK_EQ(size_t{ 3 }, played->All(Kind::User).size());
    over();

    // Nor when the process went away.
    played->Of->Say(L"again");
    give(L"Lost");
    played->Of->Ended(L"");
    unread = played->Of->TakeUnread();
    CHECK(unread.size() == 1 && unread[0].Text == L"Lost");
}

TEST(Session_ChoiceIsOneLineUntilSomethingElseIsSaid)
{
    Played played;
    played.Of->Chose(*Json::Parse(LR"({"model":"Opus 5.5","effort":"high"})"));
    played.Of->Chose(*Json::Parse(LR"({"model":"Opus 5.5","effort":"medium"})"));
    auto chosen = played.All(Kind::Notice, L"chosen");
    CHECK_EQ(size_t(1), chosen.size());
    CHECK_EQ(std::wstring(L"Opus 5.5 \x00B7 Medium"), TextOf(Chat::Describe(chosen[0], Recording::English()), L"line"));

    played.Of->Tell(L"cleared", Value::MakeObject());
    played.Of->Chose(*Json::Parse(LR"({"model":"Fable 5.2"})"));
    chosen = played.All(Kind::Notice, L"chosen");
    CHECK_EQ(size_t(2), chosen.size());
    CHECK_EQ(std::wstring(L"Fable 5.2"), TextOf(Chat::Describe(chosen[1], Recording::English()), L"line"));
}
