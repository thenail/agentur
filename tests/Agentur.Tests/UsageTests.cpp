#include "Test.h"
#include "Recording.h"
#include "Settings.h"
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
