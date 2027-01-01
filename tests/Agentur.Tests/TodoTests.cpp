#include "Test.h"
#include "Central.h"
#include "Recording.h"
#include "Agents/Agent.h"
#include "Times.h"
#include "Todo/TodoServer.h"
#include "Todo/TodoView.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace Agentur::Core;
using Json::TextOf;
using Json::Value;
namespace fs = std::filesystem;

namespace
{
    struct Place
    {
        fs::path Folder;
        explicit Place(std::wstring const& name = L"park") : Folder(fs::temp_directory_path() / (L"agentur-todo-" + std::to_wstring(GetCurrentProcessId()) + name)) { fs::remove_all(Folder); fs::create_directories(Folder); }
        ~Place() { std::error_code e; fs::remove_all(Folder, e); }
        Todo::File File() const { return Todo::File(Folder.generic_wstring()); }
    };

    Value Ask(Todo::Server& server, std::string const& method, std::string const& params)
    {
        auto answer = server.Answer(R"({"jsonrpc":"2.0","id":7,"method":")" + method + R"(","params":)" + params + "}");
        CHECK(answer.has_value());
        CHECK(answer->find('\n') == std::string::npos);
        auto value = Json::Parse(Json::FromUtf8(*answer));
        CHECK(value && value->Find(L"id")->AsInt() == 7);
        return *value;
    }

    /// What the tool says, with "! " before it when it went wrong.
    std::wstring Call(Todo::Server& server, std::string const& tool, std::string const& arguments)
    {
        auto result = *Ask(server, "tools/call", R"({"name":")" + tool + R"(","arguments":)" + arguments + "}").Find(L"result");
        return (Json::IsSet(result, L"isError") ? L"! " : L"") + TextOf(result.Find(L"content")->Items().at(0), L"text");
    }

    std::vector<std::wstring> Titles(Value const& rows)
    {
        std::vector<std::wstring> titles;
        for (auto const& row : rows.Items()) titles.push_back(TextOf(row, L"title"));
        return titles;
    }
}

TEST(Todo_AnAgentKeepsTheList)
{
    Place place;
    Place place2{ L"shop" };
    Todo::Server park(place.Folder.wstring()), shop(place2.Folder.wstring());
    auto hello = Ask(park, "initialize", R"({"protocolVersion":"2025-03-26","capabilities":{}})");
    CHECK_EQ(std::wstring(L"2025-03-26"), TextOf(*hello.Find(L"result"), L"protocolVersion"));
    CHECK(TextOf(*hello.Find(L"result"), L"instructions").find(place.Folder.wstring()) != std::wstring::npos);
    CHECK(!park.Answer(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
    CHECK(Ask(park, "resources/list", "{}").Find(L"error"));
    CHECK(park.Answer("not json")->find("-32700") != std::string::npos);
    CHECK_EQ(size_t(4), Ask(park, "tools/list", "{}").Find(L"result")->Find(L"tools")->Items().size());

    CHECK(Call(park, "list", "{}").find(L"There is nothing on the list.") != std::wstring::npos);
    auto steps = R"({"items":[{"title":"Build 1.0.2","who":"agent","group":"1.0.2 to the iPads"},{"title":"Install it\non the iPad","who":"user","group":"1.0.2 to the iPads","text":"In TestFlight."}]})";
    CHECK(Call(park, "add", steps).starts_with(L"Added: #1 Build 1.0.2 (for an agent; part of: 1.0.2 to the iPads)"));
    // The same again adds nothing.
    CHECK(Call(park, "add", steps).starts_with(L"Already there: #1"));
    CHECK(Call(shop, "add", R"({"items":[{"title":"Check the prices","who":"user","due":"2027-01-07"}]})").starts_with(L"Added: #1 Check the prices (for the user; due 2027-01-07)"));
    CHECK(Call(park, "add", R"({"items":[{"title":"Look at it","who":"user","due":"2027-01-07"}]})").starts_with(L"Added: #3"));
    // All of them or none.
    CHECK(Call(shop, "add", R"({"items":[{"title":"One","who":"user"},{"title":"Two","who":"user","due":"2027-02-30"}]})").starts_with(L"! "));

    auto its = Call(park, "list", "{}");
    CHECK(its.find(L"#2 Install it on the iPad (for the user; part of: 1.0.2 to the iPads)\n    In TestFlight.") != std::wstring::npos);
    CHECK(its.find(L"prices") == std::wstring::npos);

    CHECK_EQ(std::wstring(L"Done: Build 1.0.2\n"), Call(park, "finish", R"({"numbers":[1]})"));
    CHECK(Call(park, "finish", R"({"numbers":[99]})").starts_with(L"! "));
    CHECK(Call(park, "list", "{}").find(L"#1") == std::wstring::npos);
    CHECK(Call(park, "change", R"({"number":3,"due":"","title":"Compare the prices"})").starts_with(L"Changed: #3 Compare the prices (for the user)"));
    CHECK(Call(park, "change", R"({"number":3,"title":" "})").starts_with(L"! "));
    CHECK(Call(park, "change", R"({"number":1,"done":false})").starts_with(L"Changed: #1"));
    auto list = place.File().Read();
    CHECK(list->Items.size() == 3 && Todo::SameFolder(list->Items[0].Project, place.Folder.wstring()));
    CHECK_EQ(size_t(1), place2.File().Read()->Items.size());
}

TEST(Todo_WhatIsLeftIsSeenByFeature)
{
    Place place;
    Todo::Server park(place.Folder.wstring());
    CHECK(Call(park, "add", R"({"items":[{"title":"Commit swings","who":"agent","group":"Swings to users"},{"title":"Try swings","who":"user","group":"Swings to users"},)"
                            R"({"title":"Paint","who":"agent","feature":"Fence"},{"title":"Commit gate","who":"agent","group":"Gate to users"}]})").find(L"feature: Fence") != std::wstring::npos);
    auto told = Call(park, "list", "{}");
    CHECK(told.find(L"Features on the list: Fence (1).") != std::wstring::npos && told.find(L"Without a feature: #1, #2, #4.") != std::wstring::npos);
    // Several at once; all of them or none.
    CHECK(Call(park, "change", R"({"numbers":[1,99],"feature":"Playground"})").starts_with(L"! "));
    CHECK(place.File().Read()->Items[0].Feature.empty());
    CHECK(Call(park, "change", R"({"feature":"Playground"})").starts_with(L"! "));
    CHECK_EQ(std::wstring(L"Changed: #1 Commit swings\nChanged: #2 Try swings\n"), Call(park, "change", R"({"numbers":[1,2],"feature":"Playground"})"));
    // Written in another way it is the same one.
    CHECK(Call(park, "add", R"({"items":[{"title":"Oil the swings","who":"agent","feature":"playground"}]})").starts_with(L"Added: #5"));

    auto say = Recording::English().Say;
    auto list = *place.File().Read();
    auto page = Todo::Page(list, L"2026-12-27", Time::Now(), say, L"en-US");
    auto const& features = *page.Find(L"groups")->Items().at(0).Find(L"features");
    // By name, and after them the steps that have no feature yet.
    CHECK((Titles(features) == std::vector<std::wstring>{ L"Fence", L"Playground", L"Gate to users" }));
    auto const& playground = features.Items()[1];
    CHECK_EQ(std::wstring(L"3 left"), TextOf(playground, L"end"));
    CHECK((Titles(*playground.Find(L"rows")) == std::vector<std::wstring>{ L"Commit swings", L"Try swings", L"Oil the swings" }));
    CHECK_EQ(std::wstring(L"Swings to users"), TextOf(playground.Find(L"rows")->Items()[0], L"waits"));
    CHECK(TextOf(playground.Find(L"tools")->Items()[0], L"key").starts_with(L"start feature 1|"));
    auto message = Todo::MessageForFeature(list, *list.Find(1), say);
    CHECK(message.find(L"\"Playground\"") != std::wstring::npos && message.find(L"- #1: Commit swings\n- #2: Try swings\n- #5: Oil the swings\n") != std::wstring::npos);
    CHECK(Titles(*Todo::ProjectPage(list, nullptr, L"2026-12-27", Time::Now(), say, L"en-US").Find(L"groups")->Items().at(0).Find(L"features")).size() == 3);
}

TEST(Todo_ALongListComesWithoutItsTexts)
{
    Place place;
    Todo::Server park(place.Folder.wstring());
    std::string text(5000, 'x');
    for (auto title : { "One", "Two" }) Call(park, "add", std::string(R"({"items":[{"title":")") + title + R"(","who":"agent","text":")" + text + R"("}]})");
    CHECK(Call(park, "list", "{}").find(L"xxx") != std::wstring::npos);
    Call(park, "add", R"({"items":[{"title":"Three","who":"agent","text":")" + text + R"("}]})");
    auto told = Call(park, "list", "{}");
    CHECK(told.size() < 3000 && told.find(L"xxx") == std::wstring::npos && told.find(L"#3 Three") != std::wstring::npos);
    // What is to be sorted is said before the items.
    CHECK(told.find(L"Without a feature: #1, #2, #3.") < told.find(L"#1 One"));
    auto two = Call(park, "list", R"({"numbers":[2,9]})");
    CHECK(two.starts_with(L"#2 Two") && two.find(L"xxx") != std::wstring::npos && two.find(L"There is no item 9.") != std::wstring::npos && two.find(L"One") == std::wstring::npos);
}

TEST(Todo_SeveralWriteAtOnceAndNothingIsLost)
{
    Place place;
    std::vector<std::thread> writers;
    std::atomic<int> failed{ 0 };
    for (int w = 0; w < 4; ++w)
        writers.emplace_back([&, w]
        {
            for (int i = 0; i < 15; ++i)
                if (!place.File().Change([&](Todo::List& list) { list.Add({ 0, L"C:\\Dev\\Park", std::to_wstring(w * 100 + i) }); })) ++failed;
        });
    for (auto& each : writers) each.join();
    CHECK_EQ(0, failed.load());
    auto list = place.File().Read();
    CHECK(list && list->Items.size() == 60 && list->Last == 60);

    // One that cannot be read is left as it is.
    auto path = place.Folder / L".agentur" / L"todo.json";
    std::ofstream(path, std::ios::binary | std::ios::trunc) << "{ \"items\": [ half";
    CHECK(!place.File().Read());
    CHECK(!place.File().Change([](Todo::List& each) { each.Items.clear(); }));
    CHECK_EQ(uintmax_t(17), fs::file_size(path));
}

TEST(Todo_TheListGoesWithItsProject)
{
    Place place;
    auto add = [](Todo::List& list) { list.Add({ 0, L"", L"One" }); };
    CHECK(!place.File().Exists() && place.File().Change(add) && place.File().Exists());
    // Git leaves it out, unless the user has taken that away.
    auto ignore = place.Folder / L".agentur" / L".gitignore";
    CHECK_EQ(uintmax_t(2), fs::file_size(ignore));
    fs::remove(ignore);
    CHECK(place.File().Change(add) && !fs::exists(ignore));

    // Moved, it is as it was, of the new place.
    Place there{ L"moved" };
    fs::remove_all(there.Folder);
    fs::rename(place.Folder, there.Folder);
    auto list = there.File().Read();
    CHECK(list && list->Items.size() == 2 && Todo::SameFolder(list->Items[1].Project, there.Folder.wstring()));

    // Nothing brings back a project that was removed.
    CHECK(place.File().Read()->Items.empty() && !place.File().Change(add) && !fs::exists(place.Folder));

    // Two projects may each have a number 1.
    auto of = Todo::WhichOf(L"start group 12|C:\\Dev\\My 3 parks");
    CHECK(of.Number == 12 && of.Project == L"C:\\Dev\\My 3 parks");
    CHECK_EQ(0, Todo::WhichOf(L"nothing").Number);
}

TEST(Todo_ThePage)
{
    CHECK(Todo::IsDay(L"2028-02-29"));
    CHECK(!Todo::IsDay(L"2027-02-29"));
    CHECK_EQ(5, Todo::DaysTo(L"2026-12-29", L"2027-01-03"));
    CHECK(Todo::SameFolder(L"c:/dev/park/", L"C:\\Dev\\Park"));

    double now = 1'800'000'000'000;
    Todo::List list;
    auto add = [&](wchar_t const* project, wchar_t const* title, wchar_t const* due = L"", wchar_t const* group = L"", bool user = false)
    { list.Add({ 0, project, title, L"", due, group, user, now }); };
    add(L"C:\\Dev\\Shop", L"Later", L"2027-03-01");
    add(L"C:\\Dev\\Shop", L"No day");
    add(L"C:\\Dev\\Shop", L"Soon", L"2027-01-07", L"", true);
    add(L"C:\\Dev\\Shop", L"Late", L"2026-12-20");
    add(L"C:\\Dev\\Park", L"Build", L"", L"To the iPads");
    add(L"c:\\dev\\park", L"Install", L"", L"To the iPads", true);
    add(L"C:\\Dev\\Park", L"Now", L"2026-12-27");
    add(L"C:\\Dev\\Park", L"Was done");
    add(L"C:\\Dev\\Park", L"Was done long ago");
    list.Find(8)->Done = now - 1000;
    list.Find(9)->Done = now - 8 * 24 * 3600 * 1000.0;
    CHECK_EQ(2, Todo::Pressing(list, L"2026-12-27"));

    auto say = Recording::English().Say;
    auto page = Todo::Page(list, L"2026-12-27", now, say, L"en-US");
    auto const& groups = page.Find(L"groups")->Items();
    std::vector<std::wstring> names;
    for (auto const& each : groups) names.push_back(TextOf(each, L"name"));
    CHECK((names == std::vector<std::wstring>{ L"Overdue", L"Today", L"Next 14 days", L"Park", L"Shop", L"Done in the last 7 days" }));
    CHECK((Titles(*groups[4].Find(L"rows")) == std::vector<std::wstring>{ L"Later", L"No day" }));
    CHECK_EQ(std::wstring(L"You \x00B7 Shop \x00B7 January 7"), TextOf(groups[2].Find(L"rows")->Items()[0], L"end"));
    auto const& ipads = groups[3].Find(L"features")->Items().at(0);
    CHECK_EQ(std::wstring(L"2 left"), TextOf(ipads, L"end"));
    CHECK((Titles(*ipads.Find(L"rows")) == std::vector<std::wstring>{ L"Build", L"Install" }));
    CHECK_EQ(std::wstring(L"start group 5|C:\\Dev\\Park"), TextOf(ipads.Find(L"tools")->Items()[0], L"key"));
    CHECK((Titles(*groups[5].Find(L"rows")) == std::vector<std::wstring>{ L"Was done" }));

    auto message = Todo::MessageForGroup(list, *list.Find(5), say);
    CHECK(message.find(L"\"To the iPads\"") != std::wstring::npos && message.find(L"- #5: Build\n- #6: Install\n") != std::wstring::npos);
    CHECK(Todo::MessageFor(*list.Find(3), say).ends_with(L"(#3): Soon"));
    CHECK(!TextOf(Todo::Page({}, L"2026-12-27", now, say, L"en-US"), L"nothing").empty());
    // One that cannot be read is said, and hides none of the others.
    auto some = Todo::Page(list, L"2026-12-27", now, say, L"en-US", { L"C:\\Dev\\Zoo" });
    CHECK_EQ(groups.size() + 1, some.Find(L"groups")->Items().size());
    // Those without a list come last, also when there is nothing to do.
    auto fresh = Todo::Page({}, L"2026-12-27", now, say, L"en-US", {}, { L"C:\\Dev\\Zoo" });
    auto const& last = fresh.Find(L"groups")->Items().at(0);
    CHECK(!TextOf(fresh, L"nothing").empty() && TextOf(last, L"name") == L"No list yet");
    CHECK_EQ(std::wstring(L"fill 0|C:\\Dev\\Zoo"), TextOf(last.Find(L"rows")->Items().at(0), L"key"));

    // On the project's own page its name is not said again.
    Todo::List shop;
    for (auto const& each : list.Items)
        if (Todo::SameFolder(each.Project, L"C:\\Dev\\Shop")) shop.Items.push_back(each);
    auto alone = Todo::ProjectPage(shop, nullptr, L"2026-12-27", now, say, L"en-US");
    names.clear();
    for (auto const& each : alone.Find(L"groups")->Items()) names.push_back(TextOf(each, L"name"));
    CHECK(names.back() == L"Other" && std::find(names.begin(), names.end(), L"Shop") == names.end());
    CHECK(Json::Write(alone).find(L"\x00B7 Shop") == std::wstring::npos);
    CHECK(!alone.Find(L"done"));
    alone = Todo::ProjectPage({}, nullptr, L"2026-12-27", now, say, L"en-US");
    CHECK(alone.Find(L"groups")->Items().empty() && !TextOf(alone, L"nothing").empty() && !alone.Find(L"done"));
}

TEST(Todo_AProjectsTasksAndItsListAreOne)
{
    auto now = Time::Parse(L"2026-12-27T12:00:00Z"), day = 24.0 * 60 * 60 * 1000;
    auto say = Recording::English().Say;
    Todo::List list;
    auto add = [&](wchar_t const* title, wchar_t const* due, wchar_t const* group, double done)
    { list.Add({ 0, L"C:\\Dev\\Park", title, L"", due, group, false, now }); list.Items.back().Done = done; };
    add(L"Check", L"2026-12-27", L"", 0);
    add(L"Upload", L"", L"To the iPads", 0);
    add(L"Ask", L"", L"", 0);
    add(L"Build", L"", L"To the iPads", now - 1000);
    add(L"Old", L"", L"", now - 20 * day);

    Tasks::Board board;
    board.Statuses = { L"To Do", L"In Progress", L"Done" };
    auto task = [&](wchar_t const* id, wchar_t const* title, wchar_t const* status, double since)
    {
        Tasks::Task one;
        one.File = std::wstring(L"C:\\Dev\\Park\\backlog\\tasks\\") + id + L".md";
        one.Id = id;
        one.Title = title;
        one.Status = status;
        one.Since = since;
        one.Understood = true;
        board.Tasks.push_back(one);
    };
    task(L"T-1", L"Swings", L"To Do", 0);
    task(L"T-2", L"Fence", L"Done", now - 2000);
    task(L"T-3", L"Gate", L"Done", now - day);

    auto page = Todo::ProjectPage(list, &board, L"2026-12-27", now, say, L"en-US");
    auto const& groups = page.Find(L"groups")->Items();
    CHECK_EQ(size_t(2), groups.size());
    CHECK(TextOf(groups[0], L"name") == L"Today" && TextOf(groups[1], L"name") == L"Other");
    CHECK((Titles(*groups[1].Find(L"features")) == std::vector<std::wstring>{ L"To the iPads" }));
    CHECK((Titles(*groups[1].Find(L"rows")) == std::vector<std::wstring>{ L"Ask", L"Swings" }));

    // What is done is by day, of both, however long ago.
    auto const& done = *page.Find(L"done");
    CHECK_EQ(std::wstring(L"4 done"), TextOf(done, L"end"));
    auto const& days = done.Find(L"groups")->Items();
    CHECK_EQ(size_t(3), days.size());
    CHECK(TextOf(days[0], L"name") == L"Today" && TextOf(days[1], L"name") == L"Yesterday");
    CHECK((Titles(*days[0].Find(L"rows")) == std::vector<std::wstring>{ L"Build", L"Fence" }));
    CHECK_EQ(std::wstring(L"To the iPads"), TextOf(days[0].Find(L"rows")->Items()[0], L"end"));
    CHECK((Titles(*days[1].Find(L"rows")) == std::vector<std::wstring>{ L"Gate" }));
    CHECK((Titles(*days[2].Find(L"rows")) == std::vector<std::wstring>{ L"Old" }));

    // A project with only one of them shows that one.
    CHECK_EQ(std::wstring(), TextOf(Todo::ProjectPage({}, &board, L"2026-12-27", now, say, L"en-US").Find(L"groups")->Items().at(0), L"name"));
}

TEST(Todo_TheAgentIsToldWhereTheProjectSaysHowItIsReleased)
{
    Place place;
    for (auto file : { L"RELEASE.md", L"docs/store/IOS_BUILD.md", L"docs/ideas.md", L"node_modules/x/deploy.md", L"src/build.md" })
    {
        fs::create_directories((place.Folder / file).parent_path());
        std::ofstream(place.Folder / file) << "x";
    }
    CHECK((Todo::ReleaseDocuments(place.Folder.wstring()) == std::vector<std::wstring>{ L"RELEASE.md", L"docs\\store\\IOS_BUILD.md" }));
    Todo::Server server(place.Folder.wstring());
    CHECK(Call(server, "list", "{}").find(L"IOS_BUILD.md") != std::wstring::npos);
    CHECK(Todo::ReleaseDocuments(L"C:\\there is no such folder").empty());
}

TEST(Todo_TheRulesAreWrittenForAnAgentThatReadsThemFromAFolder)
{
    Place place;
    auto folder = place.Folder / L"rules";
    auto path = folder / L".github" / L"instructions" / L"todo.instructions.md";
    CHECK(Todo::WriteRules(folder.wstring()) && fs::file_size(path) > 500);
    auto size = fs::file_size(path);
    std::ofstream(path) << "old";
    CHECK(Todo::WriteRules(folder.wstring()) && fs::file_size(path) == size);
    CHECK(Todo::WriteRules(folder.wstring()) && fs::file_size(path) == size);
}

TEST(Central_EachAgentIsToldOfTheProjects)
{
    std::vector<std::wstring> folders{ L"C:\\Dev\\Park", L"C:\\Dev\\Blue bus" };
    auto about = Agentur::Core::Central::About(folders);
    for (auto const& each : folders) CHECK(about.find(L"- " + each + L"\n") != std::wstring::npos);
    for (auto const& agent : Agents::All())
    {
        // OpenCode is not told of them yet.
        if (!agent.WithProjects) continue;
        auto arguments = agent.WithProjects(folders, about);
        for (auto const& each : folders) CHECK(std::find(arguments.begin(), arguments.end(), each) != arguments.end());
        // As it starts, or from a folder.
        CHECK((std::find(arguments.begin(), arguments.end(), about) != arguments.end()) == agent.RulesVariable.empty());
        auto none = agent.WithProjects({}, about);
        CHECK(std::find(none.begin(), none.end(), L"--add-dir") == none.end());
    }
    Place place;
    CHECK(Agentur::Core::Central::WriteRules(place.Folder.wstring(), about));
    CHECK(fs::exists(place.Folder / L".github" / L"instructions" / L"projects.instructions.md"));
}

TEST(Todo_EachAgentIsGivenTheTools)
{
    auto settings = Todo::ServerSettings(L"C:\\Program Files\\Agentur\\agentur-todo.exe", L"C:\\Dev\\Park");
    auto parsed = Json::Parse(settings);
    CHECK(parsed && parsed->Find(L"mcpServers")->Find(L"agentur-todo")->Find(L"args")->Items().size() == 2);
    for (auto const& agent : Agents::All())
    {
        CHECK(agent.WithTodo);
        Agents::Launch launch;
        agent.WithTodo(settings, launch);
        // In its arguments as they are, or in its own settings.
        bool given = std::find(launch.Arguments.begin(), launch.Arguments.end(), settings) != launch.Arguments.end() ||
                     std::any_of(launch.Environment.begin(), launch.Environment.end(), [](auto const& each) { return each.second.find(L"agentur-todo.exe") != std::wstring::npos; });
        CHECK(given);
    }
}
