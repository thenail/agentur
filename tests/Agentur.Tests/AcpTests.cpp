#include "Test.h"
#include <windows.h>
#include <filesystem>
#include "Times.h"
#include <fstream>
#include "Recording.h"
#include "Agents/Acp/Listing.h"
#include "Agents/Acp/Session.h"
#include "Agents/Acp/Tools.h"
#include "Agents/Agent.h"
#include "Chat/Progress.h"
#include <algorithm>
#include <memory>

// GitHub Copilot through the Agent Client Protocol: recordings of Copilot CLI
// 1.0.129 (tests\transcripts\copilot), and what they do not have.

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
        void Say(std::string const& line) { Of->Receive(line); }
        Value Last() const { return *Json::Parse(Json::FromUtf8(Sent.back())); }
        void Update(std::string const& update) { Say(R"({"method":"session/update","params":{"sessionId":"s1","update":)" + update + "}}"); }
        /// Answers the last thing asked.
        void Reply(std::string const& result) { Say(R"({"id":)" + std::to_string(*Last().Find(L"id")->AsInt()) + R"(,"result":)" + result + "}"); }
        size_t Asked(char const* method) const { return static_cast<size_t>(std::count_if(Sent.begin(), Sent.end(), [&](auto const& line) { return line.find(std::string("\"") + method + "\"") != std::string::npos; })); }
    };

    std::unique_ptr<Played> Play(std::wstring const& name)
    {
        auto played = std::make_unique<Played>();
        Recording::Play(Recording::Load(L"copilot/" + name), *played->Of, played->Sent);
        return played;
    }

    std::string Options(std::string const& mode = "agent", std::string const& ask = "off", std::string const& model = "one")
    {
        auto prefix = std::string("https://agentclientprotocol.com/protocol/session-modes#");
        return R"({"sessionId":"s1","configOptions":[{"id":"mode","category":"mode","currentValue":")" + prefix + mode + R"(","options":[{"value":")" + prefix + R"(agent","name":"Agent"},{"value":")" +
               prefix + R"(plan","name":"Plan"},{"value":")" + prefix + R"(autopilot","name":"Autopilot"}]},{"id":"model","category":"model","currentValue":")" + model +
               R"(","options":[{"value":"one","name":"One"},{"value":"two","name":"Two"}]},{"id":"allow_all","category":"permissions","currentValue":")" + ask +
               R"(","options":[{"value":"off","name":"Manual"},{"value":"auto","name":"Assisted"},{"value":"on","name":"Allow All"}]}]})";
    }

    /// Past its beginning.
    std::unique_ptr<Played> Ready()
    {
        auto played = std::make_unique<Played>();
        played->Of->Start();
        played->Reply("{}");
        played->Reply(Options());
        CHECK(played->Of->Ready());
        return played;
    }

    Value Choice(wchar_t const* choice, wchar_t const* text = L"")
    {
        auto answer = Value::MakeObject();
        answer.Set(L"choice", choice);
        answer.Set(L"text", text);
        return answer;
    }
    std::wstring Line(Item const& item) { return TextOf(Chat::Describe(item, Recording::English()), L"line"); }
    std::wstring Right(Item const& item) { return TextOf(Chat::Describe(item, Recording::English()), L"right"); }
}

TEST(Acp_Work)
{
    auto played = Play(L"work");
    CHECK_EQ(size_t(1), played->All(Kind::User).size());
    auto answers = played->All(Kind::Answer);
    CHECK_EQ(size_t(2), answers.size());
    CHECK(answers[1].Text.starts_with(L"The badge now goes to **99**."));
    CHECK_EQ(size_t(1), played->All(Kind::Thinking).size());
    auto reads = played->All(Kind::Activity, L"Read");
    CHECK_EQ(size_t(3), reads.size());
    CHECK_EQ(std::wstring(L"Read badge.py"), Line(reads[0]));
    CHECK_EQ(std::wstring(), Right(reads[0]));
    CHECK_EQ(std::wstring(L"Lines 2\x2013" L"3"), Right(reads[1]));
    CHECK(reads[2].State == State::Failed);
    auto searches = played->All(Kind::Activity, L"Grep");
    CHECK_EQ(size_t(3), searches.size());
    CHECK_EQ(std::wstring(L"2 files"), Right(searches[0]));
    CHECK_EQ(std::wstring(L"3 lines"), Right(searches[1]));
    CHECK_EQ(std::wstring(L"0 files"), Right(searches[2]));
    CHECK_EQ(size_t(1), played->All(Kind::Activity, L"Glob").size());
    auto edit = played->All(Kind::Activity, L"Edit")[0];
    CHECK_EQ(std::wstring(L"Edited badge.py"), Line(edit));
    CHECK_EQ(std::wstring(L"+1 \x2212" L"1"), Right(edit));
    CHECK_EQ(std::wstring(L"Created test_badge.py"), Line(played->All(Kind::Activity, L"Write")[0]));
    auto commands = played->All(Kind::Activity, L"PowerShell");
    CHECK_EQ(size_t(2), commands.size());
    CHECK(commands[0].State == State::Done && commands[1].State == State::Failed);
    CHECK(TextOf(commands[0].Output, L"stdout").ends_with(L"test_badge.py"));
    // Four answered cards, and none of Copilot's own chatter.
    CHECK_EQ(size_t(4), played->All(Kind::Request).size());
    CHECK(played->All(Kind::Notice).empty());
    CHECK_EQ(128000.0, played->Of->Context().Room);
    CHECK_EQ(15133.0, played->Of->Context().Used);
}

TEST(Acp_PermissionShowsTheLinesOfTheChange)
{
    auto played = Play(L"work");
    auto edit = played->All(Kind::Request, L"Edit")[0];
    auto view = Json::WriteCompact(Chat::Describe(edit, Recording::English()));
    CHECK(view.find(LR"(["-",2,0,"    if count > 9:"])") != std::wstring::npos);
    CHECK(view.find(L"diff --git") == std::wstring::npos);
}

TEST(Acp_DeniedThenSomethingElse)
{
    auto played = Play(L"denied");
    CHECK(played->All(Kind::Request)[0].State == State::Denied);
    CHECK(played->All(Kind::Activity, L"PowerShell")[0].State == State::Denied);
    CHECK_EQ(size_t(2), played->All(Kind::User).size());
    CHECK(played->All(Kind::Notice).empty());
}

TEST(Acp_WordsWithANoAreSaidWhenTheTurnIsOver)
{
    auto played = Ready();
    played->Of->Say(L"go");
    auto prompt = std::to_string(*played->Last().Find(L"id")->AsInt());
    played->Say(R"({"id":0,"method":"session/request_permission","params":{"toolCall":{"toolCallId":"c","title":"rm x","kind":"execute","rawInput":{"command":"rm x","commands":["rm"]}},"options":[{"optionId":"n","kind":"reject_once"}]}})");
    CHECK(played->Of->Waiting());
    auto id = played->All(Kind::Request)[0].Id;
    // There is no "always" among the choices, so none is taken.
    CHECK(!played->Of->Answer(id, Choice(L"always")));
    CHECK(played->Of->Answer(id, Choice(L"deny", L"Keep it")));
    CHECK_EQ(std::wstring(L"n"), TextOf(*played->Last().Find(L"result")->Find(L"outcome"), L"optionId"));
    CHECK_EQ(size_t(1), played->All(Kind::User).size());
    played->Say(R"({"id":)" + prompt + R"(,"result":{"stopReason":"end_turn"}})");
    CHECK_EQ(std::wstring(L"Keep it"), played->All(Kind::User)[1].Text);
    CHECK(played->Of->Working());
    CHECK_EQ(size_t(2), played->Asked("session/prompt"));
    CHECK(!played->Of->Answer(id, Choice(L"allow")));
}

TEST(Acp_AlwaysSaysExactlyWhat)
{
    auto always = [](std::string const& call)
    {
        auto played = Ready();
        played->Of->Say(L"go");
        played->Say(R"({"id":0,"method":"session/request_permission","params":{"toolCall":)" + call + R"(,"options":[{"optionId":"a","kind":"allow_always"}]}})");
        return TextOf(Chat::Describe(played->All(Kind::Request)[0], Recording::English()), L"always");
    };
    CHECK_EQ(std::wstring(L"Always allow all commands with python in this conversation"),
             always(R"({"title":"python a.py","kind":"execute","rawInput":{"command":"python a.py","commands":["python"]}})"));
    CHECK_EQ(std::wstring(L"Accept all edits in this conversation"), always(R"({"title":"Edit file","kind":"edit","rawInput":{"fileName":"C:\\a","diff":""}})"));
    CHECK_EQ(std::wstring(L"Always allow everything with Rooms \x00B7 List rooms in this conversation"), always(R"({"title":"rooms-list_rooms","rawInput":{"room":"all"}})"));
    // Not tried out: not offered.
    CHECK_EQ(std::wstring(), always(R"({"title":"Read outside","kind":"read","rawInput":{"place":"C:\\"}})"));
}

TEST(Acp_AToolOfAServerIsNeverTakenForAnother)
{
    for (auto given : { R"({"query":"todo","description":"x"})", R"({"command":"x"})", R"({"pattern":"x"})", R"({"url":"x"})", R"({"path":"x","old_str":"a","new_str":"b"})", R"({"skill":"x"})" })
    {
        Item item;
        Agents::Acp::Tools::Take(item, *Json::Parse(Json::FromUtf8(std::string(R"({"title":"odd-tool","kind":"execute","rawInput":)") + given + "}")));
        CHECK_EQ(std::wstring(L"mcp__odd__tool"), item.Name);
        CHECK(!Chat::IsHidden(item.Name));
    }
}

TEST(Acp_FormsFromCopilotAndFromAServer)
{
    auto played = Play(L"ask");
    auto forms = played->All(Kind::Request, L"elicitation");
    CHECK_EQ(size_t(3), forms.size());
    CHECK_EQ(std::wstring(L"database"), TextOf(*forms[0].Output.Find(L"content"), L"where"));
    CHECK(forms[2].State == State::Denied);
    // Copilot's own call for it is not another line.
    CHECK(played->All(Kind::Activity).empty());
    // How many it may be is left out on the way, and taken from the call.
    CHECK_EQ(365, *forms[1].Input.Find(L"requested_schema")->Find(L"properties")->Find(L"days")->Find(L"maximum")->AsInt());
    auto schema = forms[0].Input.Find(L"requested_schema");
    CHECK_EQ(std::wstring(L"where"), *schema->Find(L"required")->Items()[0].AsString());

    played = Play(L"mcp");
    auto form = played->All(Kind::Request, L"elicitation")[0];
    CHECK_EQ(std::wstring(L"rooms"), TextOf(form.Input, L"mcp_server_name"));
    CHECK_EQ(std::wstring(L"Who is the room for?"), TextOf(form.Input, L"message"));
    auto picture = played->All(Kind::Activity, L"mcp__rooms__room_picture");
    CHECK_EQ(size_t(1), picture.size());
    CHECK_EQ(size_t(1), picture[0].Images.size());
}

TEST(Acp_NoLineAfterTheLastOne)
{
    auto hunks = Agents::Acp::Tools::HunksIn(L"diff --git a/a b/a\n@@ -1,3 +1,3 @@\n-a\n+b\n c\n \n");
    CHECK_EQ(size_t(3), hunks.Items()[0].Find(L"lines")->Items().size());
}

TEST(Acp_PlanAndTaskList)
{
    auto played = Play(L"plan");
    CHECK_EQ(std::wstring(L"plan"), played->Of->Mode());
    auto todo = played->All(Kind::Todo);
    CHECK_EQ(size_t(2), todo.size());
    CHECK(todo[0].Id == Chat::TodoNow && todo[1].Id.starts_with(L"todo:"));
    CHECK_EQ(size_t(2), todo[1].Input.Items().size());
    // The database the list is kept in is not anything to look at.
    CHECK(played->All(Kind::Activity).empty());
    CHECK(played->All(Kind::Thinking).empty());
}

TEST(Acp_Stopped)
{
    for (auto name : { L"stop", L"waiting" })
    {
        auto played = Play(name);
        CHECK_EQ(size_t(1), played->All(Kind::Notice, L"stopped").size());
        CHECK_EQ(std::wstring(L"Going on. "), played->All(Kind::Answer).back().Text);
    }
    CHECK(Play(L"waiting")->All(Kind::Request)[0].State == State::Withdrawn);
}

TEST(Acp_InTheBackgroundAndASubAgent)
{
    auto played = Play(L"background");
    auto commands = played->All(Kind::Activity, L"PowerShell");
    CHECK_EQ(std::wstring(L"In the background"), Right(commands[0]));
    CHECK_EQ(std::wstring(L"built"), played->All(Kind::Activity, L"BashOutput").back().Text);
    played = Play(L"agent");
    auto agent = played->All(Kind::Activity, L"Agent")[0];
    CHECK_EQ(agent.Id, played->All(Kind::Activity, L"Read")[0].Parent);
    CHECK_EQ(std::wstring(L"Look at badge"), Line(agent));
    // Copilot's call is the sub-agent, counted while it runs.
    std::vector<Item const*> all;
    for (auto const& item : played->Of->Items()) all.push_back(&item);
    auto agents = Chat::SubAgentsOf(all, Recording::English());
    CHECK_EQ(size_t(1), agents.size());
    CHECK(!agents[0].Running() && agents[0].Steps >= 1);
}

TEST(Acp_CommandsAndErrors)
{
    auto played = Play(L"command");
    CHECK_EQ(size_t(2), played->All(Kind::Answer).size());
    CHECK(played->All(Kind::Notice).empty());
    played = Play(L"error");
    // Said five times, shown once.
    CHECK_EQ(size_t(1), played->All(Kind::Notice, L"says").size());
    CHECK(played->All(Kind::Notice, L"failed")[0].Text.starts_with(L"Could not connect"));
}

TEST(Acp_TakenUpAgain)
{
    // Nothing of it is here: all that Copilot says there is.
    auto lines = Recording::Load(L"copilot/load");
    auto whole = Play(L"load"), live = Play(L"work");
    CHECK_EQ(size_t(1), whole->All(Kind::User).size());
    CHECK_EQ(live->All(Kind::Activity).size(), whole->All(Kind::Activity).size());
    CHECK_EQ(live->All(Kind::Answer).back().Id, whole->All(Kind::Answer).back().Id);

    auto again = [&](std::vector<Item> known)
    {
        Played played;
        // The ids are taken from the recording, as is the conversation's.
        for (auto& line : lines)
            if (TextOf(line.Message, L"method") == L"session/load") played.Of->Load(TextOf(*line.Message.Find(L"params"), L"sessionId"), L"2.", known);
        Recording::Play(lines, *played.Of, played.Sent);
        std::vector<Item> added;
        for (auto const& item : played.Of->TakeChanged())
            if (!item.Removed) added.push_back(item);
        return added;
    };
    // All of it is: nothing comes twice.
    auto items = live->Of->Items();
    CHECK(again(items).empty());
    // Gone on with elsewhere since: only that.
    auto last = std::find_if(items.begin(), items.end(), [](auto const& i) { return i.Name == L"Write"; });
    auto added = again({ items.begin(), last });
    CHECK_EQ(size_t(5), added.size());
    CHECK_EQ(last->Id, added[0].Id);
    // Said here, and never answered.
    Item said;
    said.Id = L"u1";
    said.Kind = Kind::User;
    said.Text = L"Make the badge go to 99";
    added = again({ said });
    CHECK(!added.empty() && added[0].Kind != Kind::User);
    said.Text = L"Something it does not have";
    CHECK(again({ said }).empty());
}

TEST(Acp_SaidWhileItIsTakenUpComesLast)
{
    Played played;
    played.Of->Load(L"s1", L"2.");
    played.Of->Start();
    played.Of->Say(L"now");
    played.Reply("{}");
    CHECK_EQ(std::wstring(L"session/load"), TextOf(played.Last(), L"method"));
    // The first was never answered, and is not a part of the next.
    played.Update(R"({"sessionUpdate":"user_message_chunk","content":{"type":"text","text":"earlier"}})");
    played.Update(R"({"sessionUpdate":"user_message_chunk","content":{"type":"text","text":"before"}})");
    played.Update(R"({"sessionUpdate":"agent_message_chunk","messageId":"a","content":{"type":"text","text":"yes"}})");
    CHECK_EQ(size_t(0), played.Asked("session/prompt"));
    played.Reply(Options());
    auto said = played.All(Kind::User);
    CHECK_EQ(size_t(3), said.size());
    CHECK_EQ(std::wstring(L"earlier"), said[0].Text);
    CHECK_EQ(std::wstring(L"before"), said[1].Text);
    CHECK_EQ(std::wstring(L"now"), said[2].Text);
    CHECK_EQ(size_t(1), played.Asked("session/prompt"));
}

TEST(Acp_AlwaysBeginsByAsking)
{
    // The user's own settings may allow everything; here it is chosen.
    Played played;
    played.Of->Start();
    played.Of->Say(L"go");
    played.Reply("{}");
    played.Reply(Options("agent", "on"));
    CHECK_EQ(std::wstring(L"allow_all"), TextOf(*played.Last().Find(L"params"), L"configId"));
    CHECK_EQ(std::wstring(L"off"), TextOf(*played.Last().Find(L"params"), L"value"));
    // Not before that is so.
    CHECK_EQ(size_t(0), played.Asked("session/prompt"));
    played.Reply(Options());
    CHECK_EQ(size_t(1), played.Asked("session/prompt"));
    CHECK_EQ(std::wstring(L"default"), played.Of->Mode());
}

TEST(Acp_AModeThatIsRefusedIsNotShown)
{
    auto played = Ready();
    played->Of->SetMode(L"plan");
    auto id = std::to_string(*played->Last().Find(L"id")->AsInt());
    played->Say(R"({"id":)" + id + R"(,"error":{"code":-32603,"message":"No"}})");
    CHECK_EQ(std::wstring(L"default"), played->Of->Mode());
}

TEST(Acp_ModesAndModels)
{
    auto played = Ready();
    CHECK((played->Of->Modes() == std::vector<Agents::Mode>{ { L"default", {} }, { L"plan", {} }, { L"auto", {} }, { L"bypassPermissions", {} } }));
    CHECK_EQ(size_t(2), played->Of->Models().size());
    // In use, so shown; whoever chose it.
    played->Update(R"({"sessionUpdate":"config_option_update",)" + Options("autopilot").substr(1) + "");
    CHECK_EQ(std::wstring(L"bypassPermissions"), played->Of->Mode());
    CHECK_EQ(std::wstring(L"bypassPermissions"), played->Of->Modes().back().Value);
    // A model chosen during a turn waits for its end, and the next message for it.
    played->Of->Say(L"go");
    auto prompt = std::to_string(*played->Last().Find(L"id")->AsInt());
    played->Of->SetModel(L"two");
    CHECK_EQ(size_t(0), played->Asked("session/set_config_option"));
    played->Say(R"({"id":)" + prompt + R"(,"result":{"stopReason":"end_turn"}})");
    CHECK_EQ(size_t(1), played->Asked("session/set_config_option"));
    played->Of->Say(L"more");
    CHECK_EQ(size_t(1), played->Asked("session/prompt"));
    played->Say(R"({"id":)" + std::to_string(*played->Last().Find(L"id")->AsInt()) + R"(,"result":)" + Options("agent", "off", "two") + "}");
    CHECK_EQ(size_t(2), played->Asked("session/prompt"));
    CHECK_EQ(std::wstring(L"two"), played->Of->Model());
}

TEST(Acp_CouldNotBegin)
{
    for (auto [error, notice] : { std::pair{ R"({"code":-32000,"message":"Authentication required"})", L"signIn" }, { R"({"code":-32002,"message":"Resource not found"})", L"notStarted" } })
    {
        Played played;
        played.Of->Start();
        played.Of->Say(L"go");
        played.Reply("{}");
        played.Say(R"({"id":2,"error":)" + std::string(error) + "}");
        CHECK(played.Of->Broken() && !played.Of->Working());
        CHECK_EQ(size_t(1), played.All(Kind::Notice, notice).size());
        // Its end says nothing more.
        played.Of->Ended(L"");
        CHECK_EQ(size_t(1), played.All(Kind::Notice).size());
    }
}

TEST(Acp_WhatItCannotDoIsRefusedNotLeft)
{
    auto played = Ready();
    played->Say(R"({"id":"x7","method":"terminal/create","params":{}})");
    CHECK_EQ(std::wstring(L"x7"), TextOf(played->Last(), L"id"));
    CHECK_EQ(-32601, *played->Last().Find(L"error")->Find(L"code")->AsInt());
}

TEST(Listing_TakesEveryPage)
{
    std::vector<std::string> sent;
    Agents::Acp::Listing listing([&](std::string const& line) { sent.push_back(line); return true; });
    listing.Start();
    listing.Receive(R"({"method":"session/update","params":{}})");
    listing.Receive(R"({"id":1,"result":{}})");
    listing.Receive(R"({"id":2,"result":{"sessions":[{"sessionId":"a","cwd":"C:\\x","title":"One","updatedAt":"2026-12-26T06:38:53.662Z"},{"sessionId":"b"}],"nextCursor":"n"}})");
    CHECK(!listing.Done());
    CHECK(sent.back().find("\"cursor\":\"n\"") != std::string::npos);
    listing.Receive(R"({"id":3,"result":{"sessions":[{"sessionId":"c","cwd":"C:\\y"}]}})");
    CHECK(listing.Done() && listing.Whole());
    CHECK_EQ(size_t(2), listing.Entries().size());
    CHECK(listing.Entries()[0].Time > 0);
}

TEST(Listing_WhoHasItOpen)
{
    CHECK_EQ(1234ul, Agents::Acp::ProcessIn(L"inuse.1234.lock"));
    for (auto name : { L"inuse..lock", L"inuse.12a.lock", L"events.jsonl", L"inuse.lock", L"inuse.99999999999.lock" }) CHECK_EQ(0ul, Agents::Acp::ProcessIn(name));
}

TEST(Listing_MarksAreFoundByTheirNames)
{
    auto home = std::filesystem::temp_directory_path() / (L"agentur-marks-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(home / L"session-state" / L"s1");
    std::filesystem::create_directories(home / L"session-state" / L"s2");
    std::ofstream(home / L"session-state" / L"s1" / L"inuse.77.lock") << "secret";
    std::ofstream(home / L"session-state" / L"s2" / L"events.jsonl") << "x";
    wchar_t before[MAX_PATH]{};
    GetEnvironmentVariableW(L"COPILOT_HOME", before, MAX_PATH);
    SetEnvironmentVariableW(L"COPILOT_HOME", home.c_str());
    auto marks = Agents::Of(L"copilot").Open();
    auto changed = Agents::Of(L"copilot").Changed(L"s2");
    CHECK_EQ(0.0, Agents::Of(L"copilot").Changed(L"..\\session-state\\s2"));
    CHECK_EQ(0.0, Agents::Of(L"copilot").Changed(L"s3"));
    SetEnvironmentVariableW(L"COPILOT_HOME", *before ? before : nullptr);
    std::filesystem::remove_all(home);
    CHECK_EQ(size_t(1), marks.size());
    CHECK(std::abs(changed - Time::Now()) < 60'000);
    CHECK_EQ(std::wstring(L"s1"), marks[0].Session);
    CHECK_EQ(77ul, marks[0].Process);
}

TEST(Agents_AreFoundByName)
{
    CHECK_EQ(std::wstring(L"copilot"), Agents::Of(L"copilot").Id);
    CHECK_EQ(std::wstring(L"claude"), Agents::Of(L"").Id);
    for (auto const& agent : Agents::All()) CHECK(agent.Make([](std::string const&) { return true; }) != nullptr);
}

TEST(Acp_NotesAboutTheShellAreNotOutput)
{
    auto ran = [](std::string const& text)
    {
        Item item;
        item.Kind = Kind::Activity;
        Agents::Acp::Tools::Take(item, *Json::Parse(LR"({"title":"x","kind":"execute","rawInput":{"command":"x"}})"));
        Agents::Acp::Tools::Finish(item, *Json::Parse(Json::FromUtf8(R"({"status":"completed","rawOutput":{"content":")" + text + R"("}})")));
        return item;
    };
    CHECK_EQ(std::wstring(L"a\nb"), TextOf(ran("a\\r\\nb\\r\\n<shellId: 0 completed with exit code 0>").Output, L"stdout"));
    CHECK_EQ(std::wstring(L"Exit code 3\na"), ran("a\\n<shellId: 1 completed with exit code 3>").Text);
    CHECK_EQ(std::wstring(L"4"), TextOf(ran("a\\n<command with shellId: 4 is still running after 9 seconds. Use read_powershell>").Output, L"backgroundTaskId"));
    // A program's own words that only look a little like it stay.
    CHECK_EQ(std::wstring(L"<html>"), TextOf(ran("<html>").Output, L"stdout"));
}
