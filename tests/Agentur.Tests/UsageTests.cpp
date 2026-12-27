#include "Test.h"
#include "Recording.h"
#include "Agents/Acp/Session.h"
#include "Agents/Agent.h"
#include "Agents/Claude/Control.h"
#include "Settings.h"
#include "Times.h"
#include "Ui/UsageRows.h"
#include <cmath>

using namespace Agentur::Core;

namespace
{
    constexpr double Mega = 1024.0 * 1024, Giga = 1024 * Mega;

    Usage::Process One(unsigned long id, std::wstring program, double seconds, double memory = 0)
    {
        Usage::Process process;
        process.Id = id;
        process.Began = id;
        process.Program = std::move(program);
        process.Seconds = seconds;
        process.Memory = memory;
        return process;
    }
    bool Near(double a, double b) { return std::abs(a - b) < 0.001; }
    std::wstring Plain(std::wstring text)
    {
        for (auto& c : text) if (c == L'\x00A0') c = L' '; else if (c == L',') c = L'.';
        return text;
    }

    Usage::Shares Taking(double cpu, double memory)
    {
        Usage::Shares shares;
        shares.Projects[1] = { cpu, memory, 0, -1 };
        return shares;
    }
}

TEST(Usage_CountsWhatHasEnded)
{
    // Ten seconds on four processors: forty seconds is all there is.
    Usage::Reading before{ 100, 4, false, { { L"a", 1, 1, 20, { One(1, L"Claude Code", 5), One(2, L"Linker", 10) } } } };
    Usage::Reading now{ 110, 4, false, { { L"a", 1, 1, 40, { One(1, L"Claude Code", 9, 300 * Mega), One(3, L"Linker", 6, 100 * Mega), One(4, L"Linker", 2, 100 * Mega) } } } };
    auto shares = Usage::Between(&before, now);
    CHECK_EQ(size_t(1), shares.Conversations.size());
    auto const& part = shares.Conversations[0];
    CHECK(Near(50, part.Takes.Cpu));
    CHECK(Near(500 * Mega, part.Takes.Memory));
    CHECK_EQ(size_t(3), part.Programs.size());
    CHECK_EQ(std::wstring(L"Claude Code"), part.Programs[0].Name);
    CHECK(Near(10, part.Programs[0].Takes.Cpu));
    // Those that were not there before have all their time from since.
    CHECK_EQ(2, part.Programs[1].Count);
    CHECK(Near(20, part.Programs[1].Takes.Cpu));
    CHECK(part.Programs[2].Name.empty() && Near(20, part.Programs[2].Takes.Cpu));
    CHECK_EQ(-1.0, part.Takes.Gpu);

    // The first time there is nothing to compare with, but the memory is known.
    auto first = Usage::Between(nullptr, now);
    CHECK_EQ(-1.0, first.Conversations[0].Takes.Cpu);
    CHECK(Near(500 * Mega, first.Projects[1].Memory));
}

TEST(Usage_ANewAgentIsNotTheOldOne)
{
    Usage::Reading before{ 0, 1, false, { { L"a", 1, 1, 90, { One(1, L"Claude Code", 90) } } } };
    // The same number, but another process, in another job.
    auto again = One(1, L"Claude Code", 2);
    again.Began = 77;
    Usage::Reading now{ 10, 1, false, { { L"a", 1, 2, 2, { again } } } };
    CHECK(Near(20, Usage::Between(&before, now).Projects[1].Cpu));
}

TEST(Usage_TheBusiestEngineCounts)
{
    auto a = One(1, L"Blender", 0), b = One(2, L"Blender", 0), c = One(3, L"Game", 0);
    a.Engines = { { L"x_eng_0", 30 }, { L"x_eng_1", 5 } };
    b.Engines = { { L"x_eng_0", 20 } };
    c.Engines = { { L"x_eng_1", 40 } };
    Usage::Reading now{ 1, 1, true, { { L"a", 1, 1, 0, { a, b } }, { L"b", 1, 1, 0, { c } }, { L"c", 2, 1, 0, { One(4, L"Git", 0) } } } };
    auto shares = Usage::Between(nullptr, now);
    CHECK(Near(50, shares.Conversations[0].Takes.Gpu));
    CHECK(Near(40, shares.Conversations[1].Takes.Gpu));
    // Not 90: they are different engines.
    CHECK(Near(50, shares.Projects[1].Gpu));
    CHECK(Near(0, shares.Projects[2].Gpu));

    auto engine = Usage::EngineIn(L"pid_123_luid_0x00000000_0x0000CAFE_phys_0_eng_3_engtype_3D");
    CHECK(engine && engine->first == 123 && engine->second == L"luid_0x00000000_0x0000CAFE_phys_0_eng_3");
    CHECK(!Usage::EngineIn(L"_Total") && !Usage::EngineIn(L"pid_") && !Usage::EngineIn(L"pid_x_eng"));
}

TEST(Usage_SurvivesTheTripToTheWindow)
{
    Usage::Reading now{ 1, 1, true, { { L"", 0, 0, -1, { One(9, L"Agentur", 1, 100 * Mega) } }, { L"a", 7, 1, 3, { One(1, L"Git", 3, 5 * Mega) } } } };
    Usage::Reading before{ 0, 4, true, {} };
    auto shares = Usage::Between(&before, now);
    auto back = Usage::Shares::FromJson(*Json::Parse(Json::WriteCompact(shares.ToJson())));
    CHECK_EQ(Json::WriteCompact(shares.ToJson()), Json::WriteCompact(back.ToJson()));
    CHECK(back.Own && Near(100 * Mega, back.Own->Memory));
    // Not measured before, though it ran.
    CHECK_EQ(-1.0, back.Own->Cpu);
    now.Processors = 4;
    now.Groups[0].Processes[0].Seconds = 2;
    before.Groups.push_back({ L"", 0, 0, -1, { One(9, L"Agentur", 1) } });
    CHECK(Near(25, Usage::Between(&before, now).Own->Cpu));
    CHECK(back.Projects.contains(7) && !back.Projects.contains(0));
}

TEST(Usage_LabelNeedsTwoInARow)
{
    Usage::Labels labels;
    auto pc = 32 * Giga;
    labels.Check(Taking(10, 9 * Giga), pc);
    CHECK(labels.Text().empty());
    labels.Check(Taking(10, 1 * Giga), pc);
    labels.Check(Taking(70, 1 * Giga), pc);
    CHECK(labels.Text().empty());
    labels.Check(Taking(71, 1 * Giga), pc);
    CHECK_EQ(std::wstring(L"CPU 71 %"), Plain(labels.Text()[1]));
    // Memory says more, and it is the whole number that is shown.
    labels.Check(Taking(80, 8.3 * Giga), pc);
    CHECK_EQ(std::wstring(L"8 GB"), Plain(labels.Text()[1]));
    labels.Check(Taking(1, 1 * Giga), pc);
    CHECK_EQ(size_t(1), labels.Text().size());
    labels.Check(Taking(1, 1 * Giga), pc);
    CHECK(labels.Text().empty());
    // Gone with its agents.
    labels.Check(Taking(99, 0), pc);
    labels.Check(Taking(99, 0), pc);
    labels.Check({}, pc);
    CHECK(labels.Text().empty());
}

TEST(Usage_ALimitCanBeWorkedWith)
{
    CHECK_EQ(0, AppSettings::CpuLimitOf(0));
    CHECK_EQ(10, AppSettings::CpuLimitOf(3));
    CHECK_EQ(0, AppSettings::CpuLimitOf(100));
}

TEST(Usage_Written)
{
    CHECK_EQ(std::wstring(L"350 MB"), Plain(Usage::Bytes(350 * Mega)));
    CHECK_EQ(std::wstring(L"1 GB"), Plain(Usage::Bytes(1023.9 * Mega)));
    CHECK_EQ(std::wstring(L"2.1 GB"), Plain(Usage::Bytes(2.1 * Giga)));
    CHECK_EQ(std::wstring(L"8 GB"), Plain(Usage::Bytes(8.01 * Giga)));
    CHECK_EQ(std::wstring(L"12 GB"), Plain(Usage::Bytes(12.4 * Giga)));
    CHECK_EQ(std::wstring(L"\x2014"), Usage::Percent(-1));
    auto say = Recording::English().Say;
    CHECK_EQ(std::wstring(L"CPU 34 % \x00B7 Memory 2.1 GB \x00B7 GPU 0 %"), Plain(Usage::Line({ 34.2, 2.1 * Giga, 0, 0 }, say)));
    CHECK_EQ(std::wstring(L"Memory 5 MB"), Plain(Usage::Line({ -1, 5 * Mega, 0, -1 }, say)));
}

TEST(Usage_Rows)
{
    Usage::Shares shares;
    shares.Conversations = { { L"b", 2, { 1, Mega, 0, -1 }, {} },
                             { L"a", 1, { 28, Mega, 0, -1 }, { { L"Linker", 12, { 20, Mega, 0, -1 } }, { L"Claude Code", 1, { 3, Mega, 0, -1 } }, { L"", 0, { 5, 0, 0, -1 } } } },
                             { L"new", 1, { 0, Mega, 0, -1 }, {} } };
    shares.Projects = { { 1, { 28, 2 * Mega, 0, -1 } }, { 2, { 1, Mega, 0, -1 } } };
    shares.Own = Usage::Use{ 1, 100 * Mega, 0, -1 };
    Ui::Project zebra{ 1, L"C:\\Dev\\zebra" }, apple{ 2, L"C:\\Dev\\Apple" };
    zebra.CpuLimit = 30;
    std::vector<Json::Value> conversations{ *Json::Parse(L"{\"id\":\"a\",\"title\":\"Fix it\"}"), *Json::Parse(L"{\"id\":\"b\",\"title\":\"Other\"}"), *Json::Parse(L"{\"id\":\"new\",\"title\":\"\"}") };
    auto say = Recording::English().Say;
    auto rows = Ui::UsageRows(shares, { zebra, apple }, conversations, { L"2" }, { L"a" }, say);
    std::wstring titles;
    for (auto const& row : rows) titles += row.Title + L"|";
    CHECK_EQ(std::wstring(L"Apple|zebra|Fix it|Linker \x00D7" L"12|Claude Code|Ended processes|New conversation|Agentur|"), titles);
    CHECK_EQ(std::wstring(L"28 % of 30 %"), Plain(rows[1].Cpu));
    CHECK_EQ(std::wstring(L"28 %"), Plain(rows[2].Cpu));
    CHECK(rows[5].Memory.empty());
    CHECK(!rows[0].Open && rows[1].Open && rows[2].Open && !rows[6].Open);

    // A project keeps its limits on the way to the window.
    auto back = Ui::Project::FromJson(zebra.ToJson());
    CHECK_EQ(30, back.CpuLimit);
}

TEST(Usage_TheBusiestOfSeveral)
{
    CHECK_EQ(Usage::Busiest({}), 0.0);
    CHECK_EQ(Usage::Busiest({ { L"3D", 12.0 }, { L"Copy", 40.0 }, { L"Video", 3.0 } }), 40.0);
    // Several programs' shares of an engine can add up to a little more than all of it.
    CHECK_EQ(Usage::Busiest({ { L"3D", 103.0 } }), 100.0);
}

TEST(Usage_HowMuchOfThePlan)
{
    namespace Control = Agents::Claude::Control;
    // As Claude Code answers when it is asked, and as it tells with a reply.
    auto asked = Control::PlanAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"plan","response":{"rate_limits_available":true,"rate_limits":{)"
        R"("five_hour":{"utilization":1,"resets_at":"2026-12-27T02:40:00+00:00"},"seven_day":{"utilization":39,"resets_at":"2026-12-28T11:00:00+00:00"},"seven_day_opus":null,"tangelo":{"utilization":5}}}}})");
    CHECK(asked && asked->size() == 2);
    CHECK(!Control::PlanAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"start","response":{}}})"));
    // Paid by use: an answer, with nothing in it.
    auto none = Control::PlanAnswer(R"({"type":"control_response","response":{"subtype":"success","request_id":"plan","response":{"rate_limits_available":false,"rate_limits":null}}})");
    CHECK(none && none->empty());

    auto now = Time::Parse(L"2026-12-26T22:00:00Z");
    Usage::Plan plan;
    CHECK(plan.Take(*asked, now));
    CHECK(!plan.Take(*asked, now + 1));
    auto say = Recording::English().Say;
    auto words = Usage::Tell(plan, L"Claude", now, say, L"en-US");
    CHECK_EQ(words.Percent, 1);
    CHECK_EQ(words.Label, std::wstring(L"5h"));
    CHECK(!words.High);
    CHECK(words.Tip.starts_with(L"Claude plan\n5-hour limit: 1 % \x00B7 resets "));
    CHECK(words.Tip.find(L"\nWeekly limit: 39 % \x00B7 resets Mon ") != std::wstring::npos);

    auto event = Control::LimitsIn(*Json::Parse(LR"({"status":"allowed","unifiedWindows":{"five_hour":{"utilization":0.85,"resetsAt":1798339200}}})"));
    CHECK(plan.Take(event, now));
    // The other limit stays as it was.
    CHECK_EQ(plan.Limits.size(), size_t{ 2 });
    auto back = Usage::Tell(Usage::Plan::FromJson(plan.ToJson()), L"Claude", now, say, L"en-US");
    CHECK_EQ(back.Percent, 85);
    CHECK(back.High);
    // A model with a limit of its own is there as long as Claude lists it.
    auto listed = [](std::string const& models) { return *Control::PlanAnswer(R"({"type":"control_response","response":{"request_id":"plan","response":{"rate_limits":{"five_hour":{"utilization":7},"model_scoped":[)" + models + "]}}}}"); };
    Usage::Plan scoped;
    CHECK(scoped.Take(listed(R"({"display_name":"Fable","utilization":12,"resets_at":"2026-12-28T11:00:00+00:00"},{"display_name":"Opus","utilization":null})"), now, true));
    auto its = Usage::Tell(Usage::Plan::FromJson(scoped.ToJson()), L"Claude", now, say, L"en-US");
    CHECK_EQ(its.Lines.size(), size_t{ 2 });
    CHECK(its.Lines.back().Name == L"Weekly limit (Fable)" && its.Lines.back().Percent == 12 && its.Lines.back().Resets.starts_with(L"resets Mon "));
    // With a reply it has no name.
    scoped.Take(Control::LimitsIn(*Json::Parse(LR"({"unifiedWindows":{"seven_day_overage_included":{"utilization":0.9,"resetsAt":1798455600}}})")), now);
    CHECK(scoped.Limits.size() == 2 && scoped.Limits[1].Model == L"Fable" && std::lround(scoped.Limits[1].Percent) == 90);
    CHECK(scoped.Take(listed(""), now, true));
    CHECK_EQ(scoped.Limits.size(), size_t{ 1 });
    // It has begun again since.
    CHECK_EQ(Usage::Tell(plan, L"Claude", plan.Limits[0].Resets + 1, say, L"en-US").Percent, 0);
    CHECK_EQ(Usage::Tell({}, L"Copilot", now, say, L"en-US").Percent, -1);
}

TEST(Usage_HowMuchOfCopilotsPlan)
{
    // As Copilot 1.0.129 answers. It may come in pieces, and after others.
    std::string body = R"({"jsonrpc":"2.0","id":1,"result":{"quotaSnapshots":{"chat":{"isUnlimitedEntitlement":false,"remainingPercentage":75.5,"resetDate":"2027-01-15T12:00:00.000Z","hasQuota":true},)"
                       R"("completions":{"remainingPercentage":100,"hasQuota":true},"premium_interactions":{"isUnlimitedEntitlement":false,"remainingPercentage":0,"hasQuota":false}}}})";
    auto framed = [](std::string const& text) { return "Content-Length: " + std::to_string(text.size()) + "\r\n\r\n" + text; };
    auto all = framed(R"({"jsonrpc":"2.0","method":"something"})") + framed(body);
    std::string heard = all.substr(0, all.size() - 9);
    CHECK(!Agents::Acp::PlanAnswer(heard));
    heard += all.substr(all.size() - 9);
    auto limits = Agents::Acp::PlanAnswer(heard);
    // The one that the plan does not have is not used up.
    CHECK(limits && limits->size() == 1);

    Usage::Plan plan;
    auto now = Time::Parse(L"2026-12-26T22:00:00Z");
    plan.Take(*limits, now);
    auto words = Usage::Tell(plan, L"Copilot", now, Recording::English().Say, L"en-US");
    CHECK_EQ(words.Percent, 25);
    CHECK_EQ(words.Label, std::wstring(L"1mo"));
    CHECK(words.Tip.starts_with(L"Copilot plan\nChat this month: 25 % \x00B7 resets "));
    // An error is an answer: it does not tell.
    heard = framed(R"({"jsonrpc":"2.0","id":1,"error":{"code":-32601}})");
    auto none = Agents::Acp::PlanAnswer(heard);
    CHECK(none && none->empty());
    // Claude Code's are lines.
    heard = "{}\n" R"({"type":"control_response","response":{"request_id":"plan","response":{"rate_limits":{"five_hour":{"utilization":7}}}}})" "\n";
    auto claude = Agents::Of(L"claude").PlanAnswer(heard);
    CHECK(claude && claude->size() == 1);
}

TEST(Usage_HeatFromCoreTemp)
{
    std::string shared(4096, '\0');
    auto put = [&](size_t at, auto value) { memcpy(shared.data() + at, &value, sizeof(value)); };
    auto heat = [&] { return Agentur::Core::Usage::HeatIn(shared); };
    CHECK(!heat());
    put(1024, 105u); // TjMax
    put(1536, 4u);   // cores
    put(1540, 1u);   // processors
    CHECK(!heat());  // nothing measured yet
    float degrees[]{ 50, 63, 48, 51 };
    for (size_t i = 0; i < 4; ++i) put(1544 + 4 * i, degrees[i]);
    CHECK(heat() && heat()->Cores.size() == 4 && heat()->Hottest == 63 && heat()->Most == 105 && std::abs(heat()->Percent() - 60) < .01);
    // As the distance to the highest, and in Fahrenheit.
    shared[2685] = 1;
    CHECK(heat() && heat()->Hottest == 105 - 48);
    shared[2685] = 0;
    shared[2684] = 1;
    for (size_t i = 0; i < 4; ++i) put(1544 + 4 * i, degrees[i] * 9 / 5 + 32);
    CHECK(heat() && std::abs(heat()->Hottest - 63) < .01);
    put(1536, 4000u);
    CHECK(!heat());
    CHECK(!Agentur::Core::Usage::HeatIn("short"));
}
