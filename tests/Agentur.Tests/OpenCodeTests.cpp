#include "Test.h"
#include "Recording.h"
#include "Agents/Acp/OpenCode.h"
#include "Agents/Acp/Session.h"
#include "Agents/Agent.h"
#include <algorithm>
#include <memory>

// OpenCode through the Agent Client Protocol: recordings of OpenCode 2.7.0
// with its free model (tests\transcripts\opencode). What it shares with
// Copilot is in AcpTests.cpp.

using namespace Agentur::Core;
using Chat::Item;
using Chat::Kind;
using Chat::State;
using Json::TextOf;
using Json::Value;

namespace
{
    struct Played
    {
        std::vector<std::string> Sent;
        std::unique_ptr<Agents::Session> Of = std::make_unique<Agents::Acp::Session>([this](std::string const& line) { Sent.push_back(line); return true; }, [] { return 1000.0; });

        std::vector<Item> All(Kind kind, std::wstring const& name = {}) const
        {
            std::vector<Item> found;
            for (auto const& item : Of->Items())
                if (item.Kind == kind && !item.Removed && (name.empty() || item.Name == name)) found.push_back(item);
            return found;
        }
    };

    std::unique_ptr<Played> Play(std::wstring const& name)
    {
        auto played = std::make_unique<Played>();
        Recording::Play(Recording::Load(L"opencode/" + name), *played->Of, played->Sent);
        return played;
    }

    std::wstring Line(Item const& item) { return TextOf(Chat::Describe(item, Recording::English()), L"line"); }
    std::wstring Right(Item const& item) { return TextOf(Chat::Describe(item, Recording::English()), L"right"); }

    Value SettingsIn(Agents::Launch const& launch)
    {
        for (auto const& [name, value] : launch.Environment)
            if (name == Agents::Acp::OpenCode::SettingsVariable) return Json::Parse(value).value_or(Value{});
        return {};
    }
}

TEST(OpenCode_Work)
{
    auto played = Play(L"work");
    CHECK_EQ(size_t(1), played->All(Kind::User).size());
    auto answers = played->All(Kind::Answer);
    CHECK_EQ(size_t(2), answers.size());
    CHECK(answers[1].Text.starts_with(L"Updated `src/badge.cpp`"));
    CHECK_EQ(size_t(2), played->All(Kind::Thinking).size());
    auto reads = played->All(Kind::Activity, L"Read");
    CHECK_EQ(size_t(2), reads.size());
    CHECK_EQ(std::wstring(L"Read badge.cpp"), Line(reads[0]));
    // All of it, and without the numbers it puts before the lines.
    auto file = reads[0].Output.Find(L"file");
    CHECK(file != nullptr);
    CHECK(TextOf(*file, L"content").starts_with(L"#include \"badge.h\"\n\nvoid Update("));
    CHECK_EQ(std::wstring(), Right(reads[0]));
    auto globs = played->All(Kind::Activity, L"Glob");
    CHECK_EQ(size_t(1), globs.size());
    CHECK_EQ(std::wstring(L"2 files"), Right(globs[0]));
    auto edit = played->All(Kind::Activity, L"Edit");
    CHECK_EQ(size_t(1), edit.size());
    CHECK_EQ(std::wstring(L"Edited badge.cpp"), Line(edit[0]));
    CHECK_EQ(std::wstring(L"+4 \x2212" L"1"), Right(edit[0]));
    auto commands = played->All(Kind::Activity, L"PowerShell");
    CHECK_EQ(size_t(1), commands.size());
    CHECK(commands[0].State == State::Done);
    CHECK(TextOf(commands[0].Output, L"stdout").starts_with(L"On branch master"));
    CHECK(played->All(Kind::Request).empty());
    CHECK(played->All(Kind::Notice).empty());
    CHECK_EQ(200000.0, played->Of->Context().Room);
    CHECK_EQ(8468.0, played->Of->Context().Used);
}

TEST(OpenCode_AsksWhenItIsTold)
{
    auto played = Play(L"ask");
    auto requests = played->All(Kind::Request);
    CHECK_EQ(size_t(2), requests.size());
    for (auto const& each : requests) CHECK(each.State == State::Done);
    CHECK_EQ(std::wstring(L"Edit"), requests[0].Name);
    CHECK_EQ(std::wstring(L"PowerShell"), requests[1].Name);
    // Nothing twice: the file in full and from the folder, or the folder.
    CHECK(TextOf(requests[0].Input, L"file_path").ends_with(L"\\src\\badge.cpp"));
    CHECK(!requests[0].Input.Find(L"path"));
    CHECK(!requests[1].Input.Find(L"cwd"));
    CHECK(played->All(Kind::Activity, L"Edit")[0].State == State::Done);
    CHECK(played->All(Kind::Activity, L"PowerShell")[0].State == State::Done);
    CHECK(played->All(Kind::Notice).empty());
    // Its first request has the id 0, and is answered so.
    auto answered = std::count_if(played->Sent.begin(), played->Sent.end(), [](auto const& line) { return line.find(R"("id":0,"result")") != std::string::npos; });
    CHECK_EQ(1, static_cast<int>(answered));
}

TEST(OpenCode_RefusedIsNotStopped)
{
    // It ends the turn as if it was stopped.
    auto played = Play(L"denied");
    CHECK(played->All(Kind::Request)[0].State == State::Denied);
    CHECK(played->All(Kind::Activity, L"PowerShell")[0].State == State::Denied);
    CHECK(played->All(Kind::Notice).empty());
    CHECK(!played->Of->Working());
}

TEST(OpenCode_Plans)
{
    auto played = Play(L"plan");
    CHECK_EQ(std::wstring(L"plan"), played->Of->Mode());
    auto modes = played->Of->Modes();
    CHECK_EQ(size_t(2), modes.size());
    CHECK_EQ(std::wstring(L"default"), modes[0].Value);
    CHECK_EQ(std::wstring(L"plan"), modes[1].Value);
    // Back to the usual, which it calls "build".
    played->Of->SetMode(L"default");
    auto last = Json::Parse(Json::FromUtf8(played->Sent.back()));
    CHECK_EQ(std::wstring(L"build"), TextOf(*last->Find(L"params"), L"value"));
}

TEST(OpenCode_Stopped)
{
    auto played = Play(L"stop");
    CHECK_EQ(size_t(1), played->All(Kind::Notice, L"stopped").size());
    CHECK(!played->Of->Working());
}

TEST(OpenCode_TakenUpAgain)
{
    auto whole = Play(L"load"), live = Play(L"work");
    CHECK_EQ(size_t(1), whole->All(Kind::User).size());
    CHECK_EQ(live->All(Kind::Activity).size(), whole->All(Kind::Activity).size());
    CHECK_EQ(live->All(Kind::Answer).back().Text, whole->All(Kind::Answer).back().Text);
}

TEST(OpenCode_IsToldToAskAndOfTheServers)
{
    auto launch = Agents::Acp::OpenCode::Start(L"default");
    CHECK(launch.Arguments == std::vector<std::wstring>{ L"acp" });
    auto settings = SettingsIn(launch);
    CHECK_EQ(std::wstring(L"ask"), TextOf(*settings.Find(L"permission"), L"edit"));
    CHECK_EQ(std::wstring(L"ask"), TextOf(*settings.Find(L"permission"), L"bash"));
    CHECK_EQ(std::wstring(L"allow"), TextOf(*SettingsIn(Agents::Acp::OpenCode::Start(L"bypassPermissions")).Find(L"permission"), L"bash"));

    Agents::Acp::OpenCode::WithServers(LR"({"mcpServers":{"agentur-todo":{"type":"stdio","command":"C:\\A\\todo.exe","args":["--project","C:\\P"]}}})", launch);
    settings = SettingsIn(launch);
    // What was there is kept.
    CHECK_EQ(std::wstring(L"ask"), TextOf(*settings.Find(L"permission"), L"edit"));
    auto server = settings.Find(L"mcp")->Find(L"agentur-todo");
    CHECK(server != nullptr);
    CHECK_EQ(std::wstring(L"local"), TextOf(*server, L"type"));
    auto const& command = server->Find(L"command")->Items();
    CHECK_EQ(size_t(3), command.size());
    CHECK_EQ(std::wstring(L"C:\\A\\todo.exe"), command[0].AsString().value_or(L""));
    CHECK_EQ(std::wstring(L"C:\\P"), command[2].AsString().value_or(L""));
}

TEST(OpenCode_IsInTheTable)
{
    auto const& agent = Agents::Of(L"opencode");
    CHECK_EQ(std::wstring(L"opencode"), agent.Id);
    CHECK(!agent.HasFiles);
    CHECK(agent.Open().empty());
    CHECK_EQ(0.0, agent.Changed(L"ses_1"));
    CHECK(agent.InTerminal(L"ses_1") == (std::vector<std::wstring>{ L"--session", L"ses_1" }));
}

TEST(OpenCode_TokensOfEachReply)
{
    // As `opencode session export` writes them, shortened.
    auto replies = Agents::Acp::OpenCode::RepliesIn(R"({"info":{"id":"ses_1"},"messages":[)"
        R"({"id":"msg_0","type":"model-switched","time":{"created":1798540421693},"model":{"id":"big-pickle","providerID":"opencode"}},)"
        R"({"id":"msg_1","type":"user","time":{"created":1798540422076},"text":"Go"},)"
        R"({"id":"msg_2","type":"assistant","time":{"created":1798540422103},"model":{"id":"big-pickle","providerID":"opencode","variant":"default"},)"
        R"("tokens":{"input":4450,"output":25,"reasoning":10,"cache":{"read":3328,"write":7}}},)"
        R"({"id":"msg_3","type":"assistant","time":{"created":1798540424094},"model":{"id":"gpt-5.5","providerID":"openai","variant":"high"},)"
        R"("tokens":{"input":0,"output":0,"reasoning":0,"cache":{"read":0,"write":0}}}]})");
    // The last one is being written still.
    CHECK_EQ(size_t(1), replies.size());
    auto const& reply = replies[0];
    CHECK_EQ(std::wstring(L"msg_2"), reply.Id);
    CHECK_EQ(1798540422103.0, reply.Time);
    CHECK_EQ(std::wstring(L"opencode/big-pickle"), reply.Model);
    CHECK_EQ(std::wstring(), reply.Effort);
    CHECK_EQ(4450.0, reply.Fresh);
    CHECK_EQ(7.0, reply.Kept);
    CHECK_EQ(3328.0, reply.Cached);
    CHECK_EQ(35.0, reply.Output);
    CHECK(Agents::Acp::OpenCode::RepliesIn("not JSON").empty());
    CHECK(Agents::Of(L"opencode").RepliesArguments(L"ses_1") == (std::vector<std::wstring>{ L"session", L"export", L"ses_1" }));

    CHECK_EQ(std::wstring(L"Big Pickle"), Usage::ModelName(L"opencode/big-pickle"));
    CHECK_EQ(std::wstring(L"Deepseek V4.1 Flash Free"), Usage::ModelName(L"opencode/deepseek-v4.1-flash-free"));
    CHECK_EQ(std::wstring(L"Sonnet 4.5"), Usage::ModelName(L"anthropic/claude-sonnet-4-5"));
}

TEST(OpenCode_HowMuchOfThePlan)
{
    using Agents::Acp::OpenCode::PlanAnswer;
    // Not whole yet.
    std::string heard = R"({"location":{"directory":"C:/Temp"},"da)";
    CHECK(!PlanAnswer(heard));
    // Nobody signed in: an answer with nothing in it.
    heard = R"({"location":{"directory":"C:/Temp"},"data":null})" "\n";
    auto none = PlanAnswer(heard);
    CHECK(none && none->empty());
    // As its schema says (UsageLimits.Info): OpenCode Go and a budget.
    heard = R"({"location":{"directory":"C:/Temp"},"data":{"workspace":{"id":"w1","usageURL":"https://opencode.ai/workspace/w1/usage"},)"
            R"("go":{"rolling":{"percent":12,"limited":false,"resetsAt":1798560000000},"weekly":{"percent":40,"limited":false,"resetsAt":1798848000000},)"
            R"("monthly":{"percent":85,"limited":false,"resetsAt":1800000000000}},)"
            R"("budgets":[{"id":"b1","limit":20,"spent":5,"scope":"combined","per":"set","coverage":"models","models":[{"providerID":"opencode","modelID":"kimi","name":"Kimi K3"}],)"
            R"("vendors":[],"picked":true,"shared":false,"resetsAt":1800000000000},{"id":"b2","limit":0,"spent":0,"models":[],"resetsAt":0}]}})";
    auto limits = PlanAnswer(heard);
    CHECK(limits && limits->size() == 4);
    CHECK_EQ(std::wstring(L"five_hour"), (*limits)[0].Kind);
    CHECK_EQ(12.0, (*limits)[0].Percent);
    CHECK_EQ(1798560000000.0, (*limits)[0].Resets);
    CHECK_EQ(std::wstring(L"month"), (*limits)[2].Kind);
    CHECK_EQ(std::wstring(L"budget:b1"), (*limits)[3].Kind);
    CHECK_EQ(25.0, (*limits)[3].Percent);
    CHECK_EQ(std::wstring(L"Kimi K3"), (*limits)[3].Model);

    auto now = 1798540000000.0;
    Usage::Plan plan;
    plan.Take(*limits, now, true);
    auto words = Usage::Tell(plan, L"OpenCode", now, Recording::English().Say, L"en-US");
    CHECK_EQ(12, words.Percent);
    CHECK_EQ(std::wstring(L"5h"), words.Label);
    CHECK(words.High);
    CHECK(words.Tip.starts_with(L"OpenCode plan\n5-hour limit: 12 %"));
    CHECK(words.Tip.find(L"\nMonthly limit: 85 %") != std::wstring::npos);
    CHECK(words.Tip.find(L"\nBudget (Kimi K3): 25 %") != std::wstring::npos);
    CHECK(Agents::Of(L"opencode").PlanQuestion().empty());
}
