#include "Test.h"
#include "Recording.h"
#include "Agents/Acp/Session.h"
#include "Agents/Agent.h"
#include "Agents/Claude/Control.h"
#include "Settings.h"
#include "Times.h"
#include "Ui/UsageRows.h"
#include "Usage/Owners.h"
#include "Usage/Trail.h"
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
    // The most CPU first, though it has less memory.
    CHECK_EQ(std::wstring(L"Claude Code"), part.Programs[1].Name);
    CHECK(Near(10, part.Programs[1].Takes.Cpu));
    // Those that were not there before have all their time from since.
    CHECK_EQ(2, part.Programs[0].Count);
    CHECK(Near(20, part.Programs[0].Takes.Cpu));
    CHECK(part.Programs[2].Name.empty() && Near(20, part.Programs[2].Takes.Cpu));
    CHECK_EQ(-1.0, part.Takes.Gpu);

    // The first time there is nothing to compare with, but the memory is known.
    auto first = Usage::Between(nullptr, now);
    CHECK_EQ(-1.0, first.Conversations[0].Takes.Cpu);
    CHECK(Near(500 * Mega, first.Projects[1].Memory));
}

TEST(Usage_TheCommandCountsWhatItStarted)
{
    // The agent (1) and a server it started earlier (2), then a command (5)
    // that started a compiler (6); another (7) came and went in between.
    auto agent = One(1, L"Claude Code", 10), server = One(2, L"Node.js", 1);
    server.Parent = 1;
    Usage::Reading before{ 100, 4, false, { { L"a", 1, 1, 11, { agent, server } } } };
    before.Groups[0].Commands = { { L"c", 5 } };
    agent.Seconds = 12;
    server.Seconds = 2;
    auto shell = One(5, L"bash", 1, 10 * Mega), compiler = One(6, L"Compiler", 8, 200 * Mega);
    shell.Parent = 1;
    compiler.Parent = 5;
    Usage::Reading now{ 110, 4, false, { { L"a", 1, 1, 31, { agent, server, shell, compiler } } } };
    now.Groups[0].Commands = { { L"c", 5 } };
    auto shares = Usage::Between(&before, now);
    auto const& steps = shares.Conversations[0].Steps;
    CHECK_EQ(size_t(1), steps.size());
    // The job took 20 s, of which the agent and the server 3: 17 of 40.
    CHECK(Near(42.5, steps.at(L"c").Cpu));
    CHECK(Near(210 * Mega, steps.at(L"c").Memory));
    CHECK_EQ(-1.0, steps.at(L"c").Gpu);
    auto json = Json::WriteCompact(shares.ToJson());
    CHECK_EQ(json, Json::WriteCompact(Usage::Shares::FromJson(*Json::Parse(json)).ToJson()));
    CHECK(Near(42.5, Usage::Shares::FromJson(*Json::Parse(json)).Conversations[0].Steps.at(L"c").Cpu));

    // Without a command, or before anything of it runs, there is none.
    now.Groups[0].Commands.clear();
    CHECK(Usage::Between(&before, now).Conversations[0].Steps.empty());
    now.Groups[0].Commands = { { L"c", 9 } };
    now.Groups[0].Processes.resize(2);
    now.Groups[0].Seconds = 14;
    CHECK(Usage::Between(&before, now).Conversations[0].Steps.empty());
}

TEST(Usage_EachCommandHasWhatItStarted)
{
    // A build in the background (b, from 10) and a command in the foreground
    // (f, from 20) that the agent (1) started; each has a shell and what
    // that started. The server (3) was there before both.
    auto process = [](unsigned long id, unsigned long parent, long long began, double seconds)
    {
        auto one = One(id, L"p", seconds, Mega);
        one.Parent = parent;
        one.Began = began;
        return one;
    };
    Usage::Group group{ L"a", 1, 1, -1, { process(1, 0, 1, 1), process(3, 1, 2, 1), process(11, 1, 11, 1), process(12, 11, 12, 1), process(13, 12, 25, 1),
                                         process(21, 1, 21, 1), process(22, 21, 22, 1),
                                         // Its number again, but older than its parent: another's.
                                         process(14, 22, 15, 1) } };
    group.Commands = { { L"b", 10 }, { L"f", 20 } };
    auto whose = Usage::CommandsOf(group);
    std::vector<int> expected{ -1, -1, 0, 0, 0, 1, 1, 0 };
    CHECK(whose == expected);
    auto shares = Usage::Between(nullptr, Usage::Reading{ 0, 1, false, { group } });
    CHECK(Near(4 * Mega, shares.Conversations[0].Steps.at(L"b").Memory));
    CHECK(Near(2 * Mega, shares.Conversations[0].Steps.at(L"f").Memory));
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

TEST(Usage_LabelSaysHowItIsNow)
{
    Usage::Labels labels;
    auto pc = 32 * Giga;
    // Between checks, a label neither comes nor goes.
    labels.Refresh(Taking(90, 1 * Giga), pc);
    CHECK(labels.Text().empty());
    labels.Check(Taking(78, 1 * Giga), pc);
    labels.Check(Taking(78, 1 * Giga), pc);
    CHECK_EQ(std::wstring(L"CPU 78 %"), Plain(labels.Text()[1]));
    labels.Refresh(Taking(44, 1 * Giga), pc);
    CHECK_EQ(std::wstring(L"CPU 44 %"), Plain(labels.Text()[1]));
    // Not known without an earlier reading.
    labels.Refresh(Taking(-1, 1 * Giga), pc);
    CHECK_EQ(std::wstring(L"CPU 44 %"), Plain(labels.Text()[1]));
    labels.Refresh(Taking(20, 9 * Giga), pc);
    CHECK_EQ(std::wstring(L"9 GB"), Plain(labels.Text()[1]));
    // Of memory until the CPU is too much again.
    labels.Refresh(Taking(20, 0.5 * Giga), pc);
    CHECK_EQ(std::wstring(L"512 MB"), Plain(labels.Text()[1]));
    labels.Refresh(Taking(60, 0.5 * Giga), pc);
    CHECK_EQ(std::wstring(L"CPU 60 %"), Plain(labels.Text()[1]));
    labels.Check(Taking(5, 1 * Giga), pc);
    CHECK_EQ(std::wstring(L"CPU 5 %"), Plain(labels.Text()[1]));
    labels.Check(Taking(5, 1 * Giga), pc);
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
    shares.Whole = shares.Projects = { { 1, { 28, 2 * Mega, 0, -1 } }, { 2, { 1, Mega, 0, -1 } } };
    shares.Own = Usage::Use{ 1, 100 * Mega, 0, -1 };
    Ui::Project zebra{ 1, L"C:\\Dev\\zebra" }, apple{ 2, L"C:\\Dev\\Apple" };
    zebra.CpuLimit = 30;
    std::vector<Json::Value> conversations{ *Json::Parse(L"{\"id\":\"a\",\"title\":\"Fix it\"}"), *Json::Parse(L"{\"id\":\"b\",\"title\":\"Other\"}"), *Json::Parse(L"{\"id\":\"new\",\"title\":\"\"}") };
    auto say = Recording::English().Say;
    auto rows = Ui::UsageRows(shares, { zebra, apple }, conversations, { L"2" }, { L"a" }, say);
    std::wstring titles;
    for (auto const& row : rows) titles += row.Title + L"|";
    CHECK_EQ(std::wstring(L"Apple|zebra|Fix it|Linker \x00D7" L"12|Claude Code|Ended processes|New conversation|Agentur, the app|"), titles);
    CHECK_EQ(std::wstring(L"28 % of 30 %"), Plain(rows[1].Cpu));
    CHECK_EQ(std::wstring(L"28 %"), Plain(rows[2].Cpu));
    CHECK(rows[5].Memory.empty());
    CHECK(!rows[0].Open && rows[1].Open && rows[2].Open && !rows[6].Open);

    // A project keeps its limits on the way to the window.
    auto back = Ui::Project::FromJson(zebra.ToJson());
    CHECK_EQ(30, back.CpuLimit);
}

TEST(Usage_WhoseProgramItIs)
{
    Usage::Folders folders{ { 1, L"C:\\Dev\\One" }, { 2, L"C:\\Dev\\One\\inner\\" }, { 3, L"D:\\Three" } };
    std::vector<Usage::Runs> programs{
        { 10, 4, 1, L"C:\\Windows\\", L"C:\\Editor.exe" },          // the editor is nobody's
        { 11, 10, 2, L"c:\\dev\\one\\", L"C:\\claude.exe" },        // works there
        { 12, 11, 3, L"C:\\Dev\\Ones\\", L"C:\\python.exe" },       // another's, but started by it
        { 13, 10, 3, L"C:\\Dev\\Ones\\", L"C:\\python.exe" },       // another's
        { 14, 10, 3, L"C:\\Dev\\One\\inner", L"D:\\Three\\a.exe" }, // the innermost, and where it works
        { 15, 10, 3, L"", L"D:\\Three\\a.exe" },                     // where it is
        { 16, 12, 4, L"C:\\Windows\\", L"" },                       // a grandchild
        { 17, 11, 1, L"C:\\Windows\\", L"" },                       // older than its parent
        { 18, 18, 1, L"", L"" }, { 19, 20, 1, L"", L"" }, { 20, 19, 1, L"", L"" },
    };
    CHECK(Usage::Owners(programs, folders) == (std::vector<long long>{ 0, 1, 1, 0, 2, 3, 1, 0, 0, 0, 0 }));
    CHECK(Usage::Owners(programs, {}) == std::vector<long long>(11, 0));

    // Beside it with its name, where its data is, and one that is a project itself.
    folders.clear();
    std::vector<std::wstring> data{ L"C:\\Users\\me\\AppData\\Local", L"" };
    Usage::AddFolders(folders, 1, L"C:\\Dev\\One\\", data);
    Usage::AddFolders(folders, 2, L"C:\\Dev\\One-own", data);
    Usage::AddFolders(folders, 3, L"D:\\temp", data);
    Usage::AddFolders(folders, 4, L"E:\\", data);
    CHECK_EQ(size_t(6), folders.size());
    programs = { { 1, 0, 1, L"C:\\Dev\\One-copy\\src\\", L"" }, { 2, 0, 1, L"C:\\Dev\\One-own\\", L"" }, { 3, 0, 1, L"c:\\users\\me\\appdata\\local\\one\\logs\\", L"" },
                 { 4, 0, 1, L"C:\\Users\\me\\AppData\\Local\\Temp\\", L"" }, { 5, 0, 1, L"D:\\temp\\x", L"" }, { 6, 0, 1, L"E:\\some", L"" } };
    CHECK(Usage::Owners(programs, folders) == (std::vector<long long>{ 1, 2, 1, 0, 3, 4 }));
}

TEST(Usage_OutsideAndTheRest)
{
    auto reading = [](double at, double busy, std::vector<Usage::Process> outside, std::vector<Usage::Process> rest)
    {
        Usage::Reading reading{ at, 10, false, { { L"a", 1, 1, at, { One(1, L"Claude Code", at) } }, { L"", 0, 0, -1, { One(2, L"Agentur", 0) } } } };
        if (!outside.empty()) reading.Groups.push_back({ L"", 1, 0, -1, std::move(outside) });
        reading.Groups.push_back({ L"", 0, 0, -1, std::move(rest), true });
        reading.Busy = busy;
        return reading;
    };
    // Fifty seconds on ten processors: Python was already there, uncounted.
    auto before = reading(100, 1000, {}, { One(3, L"Python", 70), One(4, L"Editor", 500, Mega) });
    auto now = reading(110, 1050, { One(3, L"Python", 80, 100 * Mega) }, { One(4, L"Editor", 505, Mega) });
    auto shares = Usage::Between(&before, now);
    CHECK(Near(10, shares.Projects[1].Cpu));
    CHECK(Near(20, shares.Whole[1].Cpu) && Near(100 * Mega, shares.Whole[1].Memory));
    CHECK(Near(10, shares.Outside[1].Takes.Cpu));
    CHECK_EQ(size_t(1), shares.Conversations.size());
    // 50 less the agent's 10 and Python's 10; the editor had 5 of it.
    CHECK(shares.Rest && Near(30, shares.Rest->Takes.Cpu));
    CHECK_EQ(size_t(2), shares.Rest->Programs.size());
    CHECK(shares.Rest->Programs[1].Name.empty() && !shares.Rest->Programs[1].Count && Near(25, shares.Rest->Programs[1].Takes.Cpu));
    CHECK_EQ(size_t(4), shares.Each().size());
    auto json = Json::WriteCompact(shares.ToJson());
    CHECK_EQ(json, Json::WriteCompact(Usage::Shares::FromJson(*Json::Parse(json)).ToJson()));

    // The reading before was only of the agents: what the others took since
    // is not known, and not all that they ever took.
    Usage::Reading agents{ 100, 10, false, { { L"a", 1, 1, 100, { One(1, L"Claude Code", 100) } } } };
    shares = Usage::Between(&agents, now);
    CHECK_EQ(-1.0, shares.Outside[1].Takes.Cpu);
    CHECK_EQ(-1.0, shares.Whole[1].Cpu);
    CHECK_EQ(-1.0, shares.Rest->Takes.Cpu);
    CHECK(Near(10, shares.Projects[1].Cpu));

    // Of many, those that take the most have a line.
    std::vector<Usage::Process> many;
    for (unsigned long i = 0; i < 30; ++i) many.push_back(One(100 + i, L"P" + std::to_wstring(i), i, (30 - i) * Mega));
    before = reading(100, 1000, {}, {});
    now = reading(110, 1000, {}, many);
    shares = Usage::Between(&before, now);
    CHECK_EQ(size_t(13), shares.Rest->Programs.size());
    CHECK_EQ(std::wstring(L"P29"), shares.Rest->Programs[0].Name);
    CHECK_EQ(std::wstring(L"P0"), shares.Rest->Programs[11].Name);
    // Together they have more than any, and are still last.
    CHECK_EQ(18, shares.Rest->Programs[12].Count);

    // Two that show the same percentage keep their places, by memory.
    now = reading(110, 1000, {}, { One(5, L"A", 1.2, Mega), One(6, L"B", 0.9, 2 * Mega), One(7, L"C", 3, 0) });
    shares = Usage::Between(&before, now);
    std::wstring names;
    for (auto const& program : shares.Rest->Programs) names += program.Name;
    CHECK_EQ(std::wstring(L"CBA"), names);
}

TEST(Usage_RowsOfWhatRunsOutside)
{
    Usage::Shares shares;
    shares.Conversations = { { L"a", 1, { 5, Mega, 0, -1 }, {} } };
    shares.Projects = { { 1, { 5, Mega, 0, -1 } } };
    shares.Outside = { { 1, { L"", 1, { 7, Mega, 0, -1 }, { { L"Python", 2, { 7, Mega, 0, -1 } } } } }, { 2, { L"", 2, { 3, Mega, 0, -1 }, { { L"Git", 1, { 3, Mega, 0, -1 } } } } } };
    shares.Whole = { { 1, { 12, 2 * Mega, 0, -1 } }, { 2, { 3, Mega, 0, -1 } } };
    shares.Own = Usage::Use{};
    shares.Rest = Usage::Part{ L"", 0, { 40, Mega, 0, -1 }, { { L"Editor", 1, {} }, { L"", 9, {} }, { L"", 0, {} } } };
    Ui::Project one{ 1, L"C:\\one" }, two{ 2, L"C:\\two" };
    one.CpuLimit = 30;
    auto say = Recording::English().Say;
    auto titles = [&](std::set<std::wstring> const& closed, std::set<std::wstring> const& open)
    {
        std::wstring all;
        for (auto const& row : Ui::UsageRows(shares, { one, two }, {}, closed, open, say)) all += std::wstring(row.Depth, L'>') + row.Title + L"|";
        return all;
    };
    CHECK_EQ(std::wstring(L"one|>New conversation|>Outside Agentur|two|Agentur, the app|Everything else|"), titles({}, {}));
    CHECK_EQ(std::wstring(L"one|two|>Git|Agentur, the app|Everything else|>Editor|>Other processes: 9|>Ended processes|"), titles({ L"1" }, { L"outside:2", L"rest" }));
    CHECK_EQ(std::wstring(L"one|>New conversation|>Outside Agentur|>>Python \x00D7" L"2|two|Agentur, the app|Everything else|"), titles({}, { L"outside:1" }));
    // The limit is only for the agents.
    CHECK_EQ(std::wstring(L"12 %"), Plain(Ui::UsageRows(shares, { one, two }, {}, {}, {}, say)[0].Cpu));
    std::set<std::wstring> keys;
    auto rows = Ui::UsageRows(shares, { one, two }, {}, {}, { L"outside:1", L"outside:2", L"rest" }, say);
    for (auto const& row : rows) keys.insert(std::to_wstring(static_cast<int>(row.Is)) + row.Id);
    CHECK_EQ(rows.size(), keys.size());
}

TEST(Usage_TheLastMinute)
{
    Usage::Trail trail;
    for (int at = 0; at <= 100; at += 2) trail.Add(at, at);
    auto lines = trail.Lines(100, 60, 100, 100);
    CHECK_EQ(size_t(1), lines.size());
    CHECK_EQ(size_t(31), lines[0].size());
    CHECK(Near(0, lines[0].front().first) && Near(60, lines[0].front().second));
    CHECK(Near(60, lines[0].back().first) && Near(0, lines[0].back().second));
    auto range = trail.Range(100);
    CHECK(range && Near(40, range->first) && Near(100, range->second));
    auto close = trail.Near(100, 20.7);
    CHECK(close && Near(20, close->first) && Near(80, close->second));

    // Not measured for a while: a gap, and no line through what is unknown.
    trail.Add(130, -1);
    trail.Add(132, 5);
    CHECK_EQ(size_t(1), trail.Lines(132, 60, 100, 100).size());
    trail.Add(134, 500);
    lines = trail.Lines(134, 60, 100, 100);
    CHECK_EQ(size_t(2), lines.size());
    CHECK(Near(0, lines[1].back().second));
    CHECK(!trail.Over(150) && trail.Over(195));
    CHECK(!trail.Range(300) && !trail.Near(300, 0) && trail.Lines(300, 60, 100, 100).empty());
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

TEST(Usage_WhatTheLimitsWentTo)
{
    // As Claude Code 2.1.337 answers: whose it is first, then the rest.
    auto const& claude = Agents::Of(L"claude");
    CHECK_EQ(claude.ReportQuestion().size(), size_t{ 2 });
    CHECK(claude.ReportQuestion()[1].find("skip_behaviors") == std::string::npos);
    Usage::Report report;
    std::vector<Usage::Limit> limits;
    std::string first = R"({"type":"control_response","response":{"subtype":"success","request_id":"start","response":{"account":{"email":"someone@example.com","organization":"Example","subscriptionType":"Claude Max","apiProvider":"firstParty"}}}})";
    std::string heard = "{\"type\":\"system\"}\n" + first.substr(0, 60);
    CHECK(!claude.ReportAnswer(heard, report, limits) && report.Email.empty());
    heard += first.substr(60) + "\n";
    CHECK(!claude.ReportAnswer(heard, report, limits));
    CHECK(report.Email == L"someone@example.com" && report.Organization == L"Example" && report.Plan == L"Claude Max" && !report.Told);
    heard += R"({"type":"control_response","response":{"request_id":"plan","response":{"rate_limits":{"five_hour":{"utilization":64}},"behaviors":{"day":{"recommendations":[)"
             R"({"key":"long_context","pct":67,"title":"Start fresh when you switch tasks","detail":"run /clear"},{"key":"new","pct":3}],"fix":{"keys":["a"],"messages":["One.","Two."]},)"
             R"("skills":[{"name":"deploy","pct":1}],"agents":[],"plugins":[],"mcp_servers":[{"name":"garden","pct":5}]},"week":{"recommendations":[]}}}}})"
             "\n";
    CHECK(claude.ReportAnswer(heard, report, limits));
    CHECK(limits.size() == 1 && limits[0].Percent == 64);
    CHECK(report.Told);
    // One without words cannot be shown.
    CHECK(report.Day.Habits.size() == 1 && report.Day.Habits[0] == (Usage::Spent{ L"Start fresh when you switch tasks", L"run /clear", 67 }));
    CHECK(report.Day.Extras.size() == 2 && report.Day.Extras[0].Name == L"garden" && report.Day.Extras[1].Percent == 1);
    CHECK_EQ(report.Day.Fix, std::wstring(L"One.\n\nTwo."));
    CHECK(report.Week == Usage::Period{});
    CHECK(Usage::Report::FromJson(report.ToJson()) == report);

    // An older one, or an error, has nothing of it: an answer all the same.
    for (auto answer : { R"({"type":"control_response","response":{"request_id":"plan","response":{"rate_limits":{"five_hour":{"utilization":7}},"behaviors":{"day":{"behaviors":[]}}}}})",
                         R"({"type":"control_response","response":{"subtype":"error","request_id":"plan","error":"No"}})" })
    {
        Usage::Report none;
        heard = std::string(answer) + "\n";
        CHECK(claude.ReportAnswer(heard, none, limits) && !none.Told);
    }
    CHECK(!Agents::Of(L"copilot").ReportQuestion);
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
