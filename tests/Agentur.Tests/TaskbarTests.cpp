#include "Test.h"
#include "Recording.h"
#include "Agents/Claude/Session.h"
#include "Settings.h"
#include "Shortcut.h"
#include "Ui/Taskbar.h"
#include <algorithm>
#include <windows.h>

using namespace Agentur::Core;
using Ui::Entry;
using Kind = Entry::Kind;
using Json::TextOf;
using Json::Value;

namespace
{
    Chat::Setting Setting()
    {
        return { [](wchar_t const* key, std::initializer_list<std::wstring_view> values)
                 {
                     std::wstring text = key;
                     for (auto value : values) text += L"|" + std::wstring(value);
                     return text;
                 }, L"C:\\Dev\\X", { L"Claude Agent", L"Claude Code" } };
    }

    Chat::Item Request(wchar_t const* tool, wchar_t const* input, wchar_t const* details = L"{}")
    {
        Chat::Item item;
        item.Id = L"request:1";
        item.Kind = Chat::Kind::Request;
        item.State = Chat::State::Open;
        item.Name = tool;
        item.Input = *Json::Parse(input);
        item.Details = *Json::Parse(details);
        return item;
    }

    Entry Is(Kind kind, std::wstring id, wchar_t const* asks = nullptr)
    {
        Entry entry;
        entry.Is = kind;
        entry.Id = entry.Title = std::move(id);
        if (asks) entry.Asks = Ui::Asked{ asks, L"Wants to run: x", true, true };
        return entry;
    }

    Ui::Notices::Change Look(Ui::Notices& notices, std::vector<Entry> const& entries, bool done = false) { return notices.Look(entries, true, done, Setting().Say); }
}

TEST(Taskbar_OnlyAWholeRequestCanBeAllowed)
{
    auto asked = [](Chat::Item const& item) { return Ui::AskedIn(item, Setting()); };
    auto push = asked(Request(L"Bash", LR"({"command":"git push origin main","description":"Push"})"));
    CHECK(push.Whole && push.CanDeny);
    CHECK_EQ(std::wstring(L"PanelRun|git push origin main"), push.Line);

    std::wstring wide(200, L'x');
    for (auto const& item : { Request(L"Bash", LR"({"command":"git push\nrm -rf ."})"), Request(L"Bash", (LR"({"command":")" + wide + LR"("})").c_str()),
                              Request(L"Bash", LR"({"command":"git push","run_in_background":true})"), Request(L"Bash", L"{\"command\":\"git \x202Epush\"}"),
                              Request(L"Bash", LR"({"command":" git push"})"),
                              Request(L"Bash", LR"({"command":"git push"})", LR"({"requires_user_interaction":true})"),
                              Request(L"Bash", LR"({"command":"git push"})", LR"({"blocked_path":"C:\\Other"})"),
                              Request(L"Write", LR"({"file_path":"C:\\Dev\\X\\a.txt","content":"a"})"),
                              // Another tool that has a "command" of its own.
                              Request(L"mcp__box__act", LR"({"command":"git push"})") })
    {
        auto one = asked(item);
        CHECK(!one.Whole);
        CHECK(one.CanDeny);
        CHECK(!one.Line.empty());
    }
    auto question = asked(Request(L"AskUserQuestion", LR"({"questions":[{"question":"Which one?","options":[]}]})"));
    CHECK(!question.Whole && !question.CanDeny);
    CHECK_EQ(std::wstring(L"Which one?"), question.Line);
    auto plan = asked(Request(L"ExitPlanMode", LR"({"plan":"Do it"})"));
    CHECK(!plan.Whole && !plan.CanDeny && !plan.Line.empty());
}

TEST(Taskbar_ThoseThatNeedTheUserAreFirst)
{
    std::vector<Entry> all{ Is(Kind::Finished, L"old"), Is(Kind::Finished, L"new"), Is(Kind::Background, L"b"), Is(Kind::Working, L"w"), Is(Kind::Waiting, L"q", L"1") };
    all[0].Since = 1;
    all[1].Since = 2;
    Ui::Sort(all);
    std::wstring order;
    for (auto const& each : all) order += each.Id + L" ";
    CHECK_EQ(std::wstring(L"q w b new old "), order);
    CHECK_EQ(std::wstring(L"Agentur\nTipWaiting|1\nTipWorking|1"), Ui::TipOf(all, Setting().Say));
    CHECK_EQ(std::wstring(L"Agentur"), Ui::TipOf({}, Setting().Say));

    auto busy = Is(Kind::Working, L"w");
    busy.Doing = L"Editing Host.cpp";
    busy.Since = 1;
    CHECK_EQ(std::wstring(L"Editing Host.cpp"), Ui::LineOf(busy, 59'000, Setting().Say, L"en-US"));
    CHECK_EQ(std::wstring(L"Editing Host.cpp \x00B7 PanelMinutes|2"), Ui::LineOf(busy, 121'000, Setting().Say, L"en-US"));
}

TEST(Taskbar_ARequestIsToldOfOnce)
{
    Ui::Notices notices;
    auto first = Look(notices, { Is(Kind::Waiting, L"a", L"1") });
    CHECK_EQ(size_t(1), first.Show.size());
    CHECK(first.Show[0].Item == L"1" && first.Show[0].CanDeny);
    CHECK(Look(notices, { Is(Kind::Waiting, L"a", L"1") }).Show.empty());
    // The next one takes its place; an answer takes it away.
    CHECK_EQ(size_t(1), Look(notices, { Is(Kind::Waiting, L"a", L"2") }).Show.size());
    auto after = Look(notices, { Is(Kind::Working, L"a") });
    CHECK((std::vector<std::wstring>{ L"a" }) == after.Remove);
    CHECK(Look(notices, { Is(Kind::Working, L"a") }).Remove.empty());
}

TEST(Taskbar_WhatIsOnScreenHasNoNotification)
{
    Ui::Notices notices;
    auto seen = Is(Kind::Waiting, L"a", L"1");
    seen.Seen = true;
    CHECK(Look(notices, { seen }).Show.empty());
    seen.Seen = false;
    CHECK(Look(notices, { seen }).Show.empty());
    // Gone to since it was shown.
    CHECK_EQ(size_t(1), Look(notices, { Is(Kind::Waiting, L"b", L"1") }).Show.size());
    auto there = Is(Kind::Waiting, L"b", L"1");
    there.Seen = true;
    CHECK_EQ(size_t(1), Look(notices, { there }).Remove.size());
}

TEST(Taskbar_DoneIsOnlyToldWhenAskedFor)
{
    auto done = Is(Kind::Finished, L"a");
    done.Unread = true;
    Ui::Notices quiet, told, late;
    Look(quiet, { Is(Kind::Working, L"a") });
    CHECK(Look(quiet, { done }).Show.empty());
    Look(told, { Is(Kind::Working, L"a") }, true);
    CHECK_EQ(size_t(1), Look(told, { done }, true).Show.size());
    CHECK(Look(told, { done }, true).Show.empty());
    // Looked at.
    CHECK_EQ(size_t(1), Look(told, {}, true).Remove.size());
    // From before Agentur was started, and a background task that is over.
    CHECK(Look(late, { done }, true).Show.empty());
    Look(late, { Is(Kind::Background, L"a") }, true);
    CHECK(Look(late, { done }, true).Show.empty());
}

TEST(Taskbar_MemoryIsWarnedOfOnce)
{
    Ui::MemoryWarning warning;
    std::map<long long, Usage::Use> uses{ { 1, { 0, 2, 0, 0 } }, { 2, { 0, 5, 0, 0 } } };
    CHECK(!warning.Check(0.85, uses, 16));
    CHECK((std::optional<long long>(2)) == warning.Check(0.95, uses, 16));
    CHECK(!warning.Check(0.95, uses, 16));
    CHECK(!warning.Check(0.85, uses, 16));
    CHECK(!warning.Check(0.95, uses, 16));
    CHECK(!warning.Check(0.7, uses, 16));
    CHECK(warning.Check(0.95, uses, 16).has_value());
    // Somebody else's doing.
    Ui::MemoryWarning other;
    CHECK(!other.Check(0.95, uses, 64));
    CHECK(!other.Check(0.95, {}, 64));
}

TEST(Shortcut_OnlyThoseThatNobodyElseNeeds)
{
    for (auto text : { L"Ctrl+Alt+Space", L"Ctrl+Shift+K", L"Win+Alt+9", L"Ctrl+F12", L"Win+Ctrl+Alt+Shift+F1" })
    {
        auto one = Shortcut::From(text);
        CHECK(one.has_value());
        if (one) CHECK_EQ(std::wstring(text), one->Text());
    }
    for (auto text : { L"", L"Alt+Space", L"Ctrl+C", L"Shift+A", L"Space", L"F5", L"Alt+F4", L"Ctrl+Alt", L"Ctrl+Alt+A+B", L"Ctrl+Alt+F99", L"Ctrl+Alt+Enter" }) CHECK(!Shortcut::From(text));
    CHECK((Shortcut{ MOD_CONTROL | MOD_ALT, VK_SPACE }) == *Shortcut::From(L"Ctrl+Alt+Space"));
}

TEST(Settings_TheTaskbarsSurviveTheFile)
{
    AppSettings settings;
    CHECK(settings.NotifyNeedsYou && !settings.NotifyDone && !settings.KeepAwake && !settings.ShowHeat && settings.QuickShortcut.empty());
    settings.NotifyNeedsYou = false;
    settings.NotifyDone = settings.KeepAwake = settings.ShowHeat = settings.PhoneExplained = true;
    settings.QuickShortcut = L"Ctrl+Alt+Space";
    CHECK(settings == AppSettings::FromJson(settings.ToJson()));
}

// ------------------------------------------------------------ the phone

namespace
{
    struct Phoned
    {
        std::vector<std::string> Sent;
        Agents::Claude::Session Of{ [this](std::string const& line) { Sent.push_back(line); return true; }, [] { return 1000.0; } };
        /// The last request of a kind, its id.
        std::string Asked(std::wstring const& subtype, bool* enabled = nullptr, std::wstring* name = nullptr)
        {
            for (auto line = Sent.rbegin(); line != Sent.rend(); ++line)
            {
                auto sent = *Json::Parse(Json::FromUtf8(*line));
                auto request = sent.Find(L"request");
                if (!request || TextOf(*request, L"subtype") != subtype) continue;
                if (enabled) *enabled = Json::IsSet(*request, L"enabled");
                if (name) *name = TextOf(*request, L"name");
                return Json::ToUtf8(TextOf(sent, L"request_id"));
            }
            return {};
        }
        void Begin(bool available = true)
        {
            Of.Start();
            Of.Receive(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + Asked(L"initialize") +
                       R"(","response":{"models":[],"commands":[],"remote_control_available":)" + (available ? "true" : "false") + "}}}");
        }
        void Connect()
        {
            Of.Receive(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + Asked(L"remote_control") +
                       R"(","response":{"session_url":"https://claude.ai/code/session_1","bridge_epoch":3}}})");
        }
        size_t Notices(std::wstring const& name) const
        {
            return static_cast<size_t>(std::count_if(Of.Items().begin(), Of.Items().end(), [&](auto const& each) { return each.Kind == Chat::Kind::Notice && each.Name == name; }));
        }
    };
    using On = Agents::Remote::State;
}

TEST(Phone_IsTurnedOnAndOff)
{
    Phoned phoned;
    // Asked for before there is a process to ask.
    phoned.Of.SetRemote(true, L"Tray badge");
    CHECK(phoned.Sent.empty());
    phoned.Begin();
    bool enabled = false;
    std::wstring name;
    CHECK(!phoned.Asked(L"remote_control", &enabled, &name).empty());
    CHECK(enabled && name == L"Tray badge");
    CHECK(phoned.Of.Remote().Is == On::Connecting);
    phoned.Connect();
    CHECK(phoned.Of.Remote().Is == On::On);
    CHECK_EQ(std::wstring(L"https://claude.ai/code/session_1"), phoned.Of.Remote().Url);
    phoned.Of.SetRemote(false, {});
    phoned.Asked(L"remote_control", &enabled);
    CHECK(!enabled);
    CHECK(phoned.Of.Remote().Is == On::Off && phoned.Of.Remote().Url.empty());
    CHECK(phoned.Of.Items().empty());
}

TEST(Phone_WhenItCannotBe)
{
    Phoned refused;
    refused.Begin(false);
    refused.Of.SetRemote(true, L"x");
    CHECK(refused.Asked(L"remote_control").empty());
    CHECK(refused.Of.Remote().Is == On::Off && refused.Of.Remote().Refused);
    CHECK_EQ(size_t(1), refused.Notices(L"remoteNotOffered"));

    Phoned failed;
    failed.Begin();
    failed.Of.SetRemote(true, L"x");
    failed.Of.Receive(R"({"type":"control_response","response":{"subtype":"error","request_id":")" + failed.Asked(L"remote_control") + R"(","error":"No network"}})");
    CHECK(failed.Of.Remote().Is == On::Off);
    CHECK_EQ(size_t(1), failed.Notices(L"remoteFailed"));

    // Only what a browser can be sent to.
    Phoned odd;
    odd.Begin();
    odd.Of.SetRemote(true, L"x");
    odd.Of.Receive(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + odd.Asked(L"remote_control") + R"(","response":{"session_url":"file:///c:/a.exe"}}})");
    CHECK(odd.Of.Remote().Is == On::Off);
}

TEST(Phone_GoesDownByItself)
{
    Phoned phoned;
    phoned.Begin();
    phoned.Of.SetRemote(true, L"x");
    phoned.Connect();
    phoned.Of.Receive(R"({"type":"system","subtype":"bridge_state","state":"failed","bridge_epoch":2})");
    CHECK(phoned.Of.Remote().Is == On::On); // an earlier one
    phoned.Of.Receive(R"({"type":"system","subtype":"bridge_state","state":"failed","bridge_epoch":3})");
    CHECK(phoned.Of.Remote().Is == On::Off);
    CHECK_EQ(size_t(1), phoned.Notices(L"remoteLost"));
    // On for all sessions in Claude Code itself.
    Phoned all;
    all.Begin();
    all.Of.Receive(R"({"type":"system","subtype":"bridge_state","state":"connected"})");
    CHECK(all.Of.Remote().Is == On::On);
    all.Of.Ended({});
    CHECK(all.Of.Remote().Is == On::Off);
}

TEST(Phone_AnsweredThereClosesTheCard)
{
    auto ask = R"({"type":"control_request","request_id":"q","request":{"subtype":"can_use_tool","tool_name":"Bash","input":{"command":"git push"}}})";
    auto cancel = R"({"type":"control_cancel_request","request_id":"q"})";
    for (bool phone : { true, false })
    {
        Phoned phoned;
        phoned.Begin();
        if (phone)
        {
            phoned.Of.SetRemote(true, L"x");
            phoned.Connect();
        }
        phoned.Of.Receive(ask);
        CHECK(phoned.Of.Waiting());
        phoned.Of.Receive(cancel);
        CHECK(!phoned.Of.Waiting());
        auto const& card = phoned.Of.Items().back();
        CHECK(card.State == Chat::State::Withdrawn);
        CHECK_EQ(std::wstring(phone ? L"AnsweredElsewhere" : L"Withdrawn"), TextOf(Chat::Describe(card, Setting()), L"line"));
        // Too late.
        auto answer = Value::MakeObject();
        answer.Set(L"choice", L"allow");
        CHECK(!phoned.Of.Answer(card.Id, answer));
    }
}

TEST(Phone_WhatIsWrittenThereIsTheUsersOwn)
{
    Phoned phoned;
    phoned.Begin();
    auto words = R"({"type":"user","message":{"role":"user","content":"And the icon?"}})";
    phoned.Of.Receive(words);
    CHECK(phoned.Of.Items().empty());
    phoned.Of.SetRemote(true, L"x");
    phoned.Connect();
    phoned.Of.Receive(words);
    CHECK_EQ(size_t(1), phoned.Of.Items().size());
    CHECK(phoned.Of.Items()[0].Kind == Chat::Kind::User && phoned.Of.Working());
    for (auto line : { R"({"type":"user","isSynthetic":true,"message":{"role":"user","content":"x"}})", R"({"type":"user","parent_tool_use_id":"t","message":{"role":"user","content":"x"}})",
                       R"({"type":"user","message":{"role":"user","content":[{"type":"text","text":"[Request interrupted by user]"}]}})" })
        phoned.Of.Receive(line);
    CHECK_EQ(size_t(1), phoned.Of.Items().size());
}
