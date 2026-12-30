#include "Test.h"
#include "Recording.h"
#include "Json.h"
#include "Tasks/View.h"
#include "Times.h"
#include <windows.h>
#include <filesystem>
#include <fstream>

using namespace Agentur::Core;
using namespace Agentur::Core::Tasks;
using Json::IsSet;
using Json::TextOf;
namespace fs = std::filesystem;

namespace
{
    /// Written by Backlog.md 2.0.6 itself, of an invented project; the folder
    /// "completed" is from before its version 2.
    std::wstring const Garden = (fs::path(REPO_ROOT) / L"tests" / L"backlog" / L"garden").wstring();

    struct Place
    {
        fs::path Folder = fs::temp_directory_path() / (L"agentur-tasks-" + std::to_wstring(GetCurrentProcessId()));
        Place() { fs::remove_all(Folder); fs::create_directories(Folder); }
        ~Place() { std::error_code e; fs::remove_all(Folder, e); }
        void Write(wchar_t const* name, std::string const& text)
        {
            auto path = Folder / name;
            fs::create_directories(path.parent_path());
            std::ofstream(path, std::ios::binary) << text;
        }
    };

    std::wstring Listed(Json::Value const& rows)
    {
        std::wstring all;
        for (auto const& row : rows.Items()) all += (TextOf(row, L"dot").empty() ? L"" : L"* ") + TextOf(row, L"title") + L" | " + TextOf(row, L"end") + L"\n";
        return all;
    }
}

TEST(Tasks_ReadsWhatBacklogWrites)
{
    Reader reader;
    CHECK(!reader.Read(Garden + L"\\backlog"));
    auto board = reader.Read(Garden);
    CHECK(board.has_value());
    CHECK_EQ(size_t(8), board->Tasks.size());
    CHECK_EQ(size_t(3), board->Statuses.size());
    for (auto const& each : board->Tasks) CHECK(each.Understood);

    auto beds = board->Find(L"gar-1");
    CHECK(beds && board->IsAtWork(*beds) && beds->Ordinal == 1000.0);
    CHECK_EQ(std::wstring(L"The plan shows every bed as a square. Use the *real* measures.\n\n- Read them from `beds.csv`\n- Round to 5 cm"), beds->Description);
    CHECK(beds->Criteria == (std::vector<Criterion>{ { L"Beds have their own shape", true }, { L"The scale is on the plan", false } }));
    CHECK_EQ(std::wstring(L"Say what's \"in season\": a list, with a colon & more"), board->Find(L"GAR-2")->Title);
    CHECK_EQ(std::wstring(L"A title that is so long that the program which writes the file decides to fold it over more than one line, as YAML allows"), board->Find(L"GAR-4")->Title);
    CHECK_EQ(std::wstring(L"N\x00E4yt\x00E4 ruusut \x2013 \x65E5\x672C\x8A9E ok"), board->Find(L"GAR-5")->Title);
    CHECK_EQ(std::wstring(L"#1 on the list: 'quotes' and [brackets]"), board->Find(L"GAR-6")->Title);
    CHECK_EQ(size_t(1), board->WaitsFor(*board->Find(L"GAR-3")).size());
    // What is in the history of a task is not its own status.
    CHECK_EQ(std::wstring(L"Done"), board->Find(L"GAR-7")->Status);
    CHECK(board->Find(L"GAR-8")->Completed && board->IsDone(*board->Find(L"GAR-7")));

    // Only what is different is read again.
    CHECK_EQ(8, reader.Opened());
    CHECK(reader.Read(Garden) == board);
    CHECK_EQ(8, reader.Opened());
}

TEST(Tasks_AreInTheOrderToTakeThem)
{
    auto say = Recording::English().Say;
    auto board = *Reader().Read(Garden);
    auto group = Group(board, say);
    CHECK_EQ(std::wstring(L"* Draw the beds to scale | 1/2\n"
                          L"Say what's \"in season\": a list, with a colon & more | High\n"
                          L"A title that is so long that the program which writes the file decides to fold it over more than one line, as YAML allows | \n"
                          L"#1 on the list: 'quotes' and [brackets] | \n"
                          L"N\x00E4yt\x00E4 ruusut \x2013 \x65E5\x672C\x8A9E ok | \n"
                          L"Print the plan on A3 | High\n"), Listed(*group.Find(L"rows")));
    // All of it on one day, the latest first.
    auto past = History(board, say, Time::Parse(L"2026-12-28T12:00:00Z"), L"en-US");
    CHECK_EQ(size_t(1), past.Items().size());
    CHECK_EQ(std::wstring(L"Move the shed | \nRemind me to water | \n"), Listed(*past.Items()[0].Find(L"rows")));

    auto details = Details(board, *board.Find(L"GAR-3"), say);
    CHECK_EQ(std::wstring(L"GAR-3"), TextOf(details, L"link"));
    CHECK(Json::WriteCompact(details).find(L"Draw the beds to scale") != std::wstring::npos);
    // Each can be started from its line, but not what is done.
    for (auto const& row : group.Find(L"rows")->Items())
        CHECK(row.Find(L"tools")->Items().size() == 1 && TextOf(row.Find(L"tools")->Items()[0], L"key") == TextOf(row, L"key"));
    for (auto const& row : past.Items()[0].Find(L"rows")->Items()) CHECK(!row.Find(L"tools"));
    CHECK_EQ(std::wstring(L"Work on GAR-3: Print the plan on A3"), MessageFor(*board.Find(L"GAR-3"), say));
}

namespace
{
    /// "1", "2<1", "3<1,2 high": what each waits for, and more words.
    Board Of(std::initializer_list<char const*> tasks)
    {
        Board board{ { L"To Do", L"In Progress", L"Done" }, {} };
        for (std::string text : tasks)
        {
            auto space = text.find(' ');
            auto more = space == std::string::npos ? std::string() : text.substr(space + 1);
            text = text.substr(0, space);
            auto cut = text.find('<');
            auto id = text.substr(0, cut), needs = cut == std::string::npos ? std::string() : text.substr(cut + 1);
            board.Tasks.push_back(ReadTask("---\nid: " + id + "\ntitle: T" + id + "\nstatus: " + (more == "done" ? "Done" : more == "work" ? "In Progress" : more == "draft" ? "Draft" : "To Do")
                + "\npriority: " + (more == "high" ? "high" : "medium") + "\ndependencies: [" + needs + "]\n---\n", std::wstring(id.begin(), id.end())));
        }
        return board;
    }

    /// "In" is the feature each is a part of, by the order of the tasks.
    Board With(Board board, std::initializer_list<wchar_t const*> in)
    {
        size_t i = 0;
        for (auto each : in) board.Tasks[i++].Milestone = each;
        board.Milestones = { ReadTask("---\nid: m-10\ntitle: \"Last\"\n---\n", L"last"), ReadTask("---\nid: m-1\ntitle: First\n---\n", L"first"), ReadTask("---\nid: m-2\ntitle: Empty\n---\n", L"empty") };
        return board;
    }
}

TEST(Tasks_WithoutFeaturesInTheOrderToTakeThem)
{
    auto group = Group(Of({ "1<2", "2<3", "3 high", "4 work", "5 done", "6<5", "7<9", "9 draft" }), Recording::English().Say);
    CHECK(!group.Find(L"features"));
    CHECK_EQ(std::wstring(L"* T4 | \nT3 | High\nT6 | \nT2 | \nT7 | \nT1 | \n"), Listed(*group.Find(L"rows")));
    auto const& rows = group.Find(L"rows")->Items();
    CHECK(!IsSet(rows[1], L"dim") && IsSet(rows[3], L"dim") && !rows[1].Find(L"waits"));
    CHECK_EQ(std::wstring(L"Waits for: T3"), TextOf(rows[3], L"waits"));

    // In a circle, and for itself: all are listed, once.
    CHECK_EQ(std::wstring(L"T4 | \nT1 | \nT2 | \nT3 | \n"), Listed(*Group(Of({ "1<2", "2<1", "3<2", "4<4,99" }), Recording::English().Say).Find(L"rows")));
}

TEST(Tasks_InFeatures)
{
    auto say = Recording::English().Say;
    // By number or by title; one that is not there is as none.
    auto board = With(Of({ "1", "2<1", "3<4", "4 work", "5 done", "6", "7" }), { L"M-10", L"last", L"m-1", L"m-10", L"m-2", L"", L"m-99" });
    auto group = Group(board, say);
    CHECK(group.Find(L"rows")->Items().empty());
    auto const& features = group.Find(L"features")->Items();
    // What cannot be started comes later, those in none at the end, and what is finished is not there.
    CHECK_EQ(std::wstring(L"* Last | 3 left\nFirst | 1 left\nOther | 2 left\n"), Listed(*group.Find(L"features")));
    CHECK_EQ(std::wstring(L"* T4 | \nT1 | \nT2 | \n"), Listed(*features[0].Find(L"rows")));
    CHECK(!IsSet(features[0], L"dim") && IsSet(features[1], L"dim") && !IsSet(features[2], L"dim"));
    CHECK_EQ(std::wstring(L"Waits for: Last"), TextOf(features[1], L"waits"));
    CHECK_EQ(std::wstring(L"T6 | \nT7 | \n"), Listed(*features[2].Find(L"rows")));

    CHECK(features[0].Find(L"tools") && features[1].Find(L"tools") && !features[2].Find(L"tools"));
    auto message = MessageForFeature(board, board.Milestones[0], say);
    CHECK(message.starts_with(L"Implement the feature \"Last\"") && message.find(L"\n\n- 4: T4\n- 1: T1\n- 2: T2\n\n") != std::wstring::npos);

    // A file that cannot be read is not lost.
    board.Tasks.push_back(ReadTask("oops", L"C:\\a\\t-1 - A.md"));
    CHECK_EQ(std::wstring(L"* Last | 3 left\nFirst | 1 left\nOther | 3 left\n"), Listed(*Group(board, say).Find(L"features")));
    // Nothing is in one, though there are some.
    CHECK(!Group(With(Of({ "1" }), {}), say).Find(L"features"));

    // Read from the files, also one that was put away.
    Place place;
    auto project = place.Folder.wstring();
    place.Write(L"backlog\\config.yml", "statuses: [Open, Closed]\n");
    place.Write(L"backlog\\tasks\\t-1.md", "---\nid: T-1\ntitle: A\nmilestone: m-0\n---\n");
    place.Write(L"backlog\\tasks\\t-2.md", "---\nid: T-2\ntitle: B\nmilestone: m-1\n---\n");
    place.Write(L"backlog\\milestones\\m-0 - publish.md", "---\nid: m-0\ntitle: \"Publish: the next\"\n---\n\n## Description\n");
    place.Write(L"backlog\\milestones\\README.md", "# Not one\n");
    place.Write(L"backlog\\archive\\milestones\\m-1 - old.md", "---\nid: m-1\ntitle: Old\n---\n");
    auto read = Reader().Read(project);
    CHECK_EQ(size_t(2), read->Tasks.size());
    CHECK_EQ(std::wstring(L"Publish: the next | 1 left\nOld | 1 left\n"), Listed(*Group(*read, say).Find(L"features")));
}

TEST(Tasks_History)
{
    auto say = Recording::English().Say;
    auto board = With(Of({ "1 done", "2 done", "3 done", "4", "5 done", "6 done", "7 draft" }), { L"m-1", L"m-1", L"m-10", L"m-10", L"", L"", L"m-1" });
    auto now = Time::Parse(L"2026-12-26T12:00:00Z"), day = 24.0 * 60 * 60 * 1000;
    auto const since = { now - 3 * day, now, now - 60, now, now - day, 0.0, now };
    size_t i = 0;
    for (auto each : since) board.Tasks[i++].Since = each;
    std::wstring all;
    auto past = History(board, say, now, L"en-US");
    for (auto const& group : past.Items())
        all += TextOf(group, L"name") + L":\n" + Listed(*group.Find(L"features")) + L"--\n" + Listed(*group.Find(L"rows"));
    // A finished feature is one line, on the day of its last task; one that goes on is named by its tasks.
    CHECK_EQ(std::wstring(L"Today:\nFirst | 2 done\n--\nT3 | Last\nYesterday:\n--\nT5 | \nOther:\n--\nT6 | \n"), all);
    CHECK(History(Of({ "1" }), say, now, L"en-US").Items().empty());

    // When it got its status, and not when it was changed.
    CHECK_EQ(Time::Parse(L"2026-12-24T10:00:00Z"), ReadTask("---\nid: T-1\ntitle: A\nupdated_date: '2026-12-26T10:00:00Z'\nfield_updated_at:\n  content: '2026-12-26T10:00:00Z'\n  status: '2026-12-24T10:00:00Z'\n---\n", L"t").Since);
    CHECK_EQ(Time::Parse(L"2026-12-26T10:00:00Z"), ReadTask("---\nid: T-1\ntitle: A\nupdated_date: '2026-12-26T10:00:00Z'\n---\n", L"t").Since);
}

TEST(Tasks_WindowsLineEndingsAreReadAsOthers)
{
    // As Git checks a task out on Windows.
    auto task = ReadTask("---\r\nid: T-1\r\ntitle: A\r\n---\r\n\r\n## Description\r\n\r\n<!-- SECTION:DESCRIPTION:BEGIN -->\r\nFirst line.\r\n\r\n- One\r\n- Two\r\n<!-- SECTION:DESCRIPTION:END -->\r\n"
                         "\r\n## Acceptance Criteria\r\n<!-- AC:BEGIN -->\r\n- [x] #1 Done\r\n- [ ] #2 Not yet\r\n<!-- AC:END -->\r\n", L"t");
    CHECK(task.Understood);
    CHECK_EQ(std::wstring(L"A"), task.Title);
    CHECK_EQ(std::wstring(L"First line.\n\n- One\n- Two"), task.Description);
    CHECK(task.Criteria == (std::vector<Criterion>{ { L"Done", true }, { L"Not yet", false } }));
}

TEST(Tasks_WhatCannotBeReadIsListed)
{
    auto unread = [](std::string const& text) { return !ReadTask(text, L"C:\\a\\t-1 - A.md").Understood; };
    CHECK(unread("") && unread("# Only text") && unread("---\nid: T-1\ntitle: A\n") && unread("---\nid: T-1\n---\n"));
    CHECK(unread("---\nid: T-1\n<<<<<<< HEAD\ntitle: A\n=======\ntitle: B\n>>>>>>> other\n---\n"));
    CHECK(!unread("---\r\nid: T-1\r\ntitle: A\r\n---\r\n"));

    Board board{ { L"To Do", L"In Progress", L"Done" }, { ReadTask("oops", L"C:\\a\\t-1 - A.md") } };
    CHECK_EQ(std::wstring(L"t-1 - A.md | Can't be read\n"), Listed(*Group(board, Recording::English().Say).Find(L"rows")));
}

TEST(Tasks_OtherWaysOfWriting)
{
    auto task = ReadTask("---\nid: \"T-2\"\ntitle: \"Say \\\"hi\\\" \\u00e5\" # a remark\ndependencies: [T-1, 'T-3']\npriority: High # soon\nstatus: Review\nlabels:\n- a\n- b\n---\n"
                         "Before\n\n## Description\n\nWithout marks\n\n### More\n\n## Acceptance Criteria\n* [X] Done one\n- [ ] #2 Two\n\n## Notes\n- [ ] not one\n", L"t.md");
    CHECK(task.Understood && task.DependsOn == (std::vector<std::wstring>{ L"T-1", L"T-3" }));
    CHECK_EQ(std::wstring(L"Say \"hi\" \x00E5"), task.Title);
    CHECK_EQ(std::wstring(L"High"), task.Priority);
    CHECK_EQ(std::wstring(L"Without marks\n\n### More"), task.Description);
    CHECK(task.Criteria == (std::vector<Criterion>{ { L"Done one", true }, { L"Two", false } }));

    // More steps than one: then it says which.
    Board board{ { L"To Do", L"In Progress", L"Review", L"Done" }, { task } };
    CHECK(board.IsAtWork(task) && board.WaitsFor(task).empty());
    CHECK_EQ(std::wstring(L"* Say \"hi\" \x00E5 | Review \x00B7 High \x00B7 1/2\n"), Listed(*Group(board, Recording::English().Say).Find(L"rows")));
}

TEST(Tasks_FolderStaysInTheProject)
{
    std::string const task = "---\nid: T-1\ntitle: A\n---\n";
    Place place;
    auto project = (place.Folder / L"project").wstring();
    place.Write(L"outside\\tasks\\t-1.md", task);
    place.Write(L"project\\planning\\todo\\tasks\\t-1.md", task);
    auto count = [&](char const* folder)
    {
        place.Write(L"project\\backlog.config.yml", "backlog_directory: \"" + std::string(folder) + "\"\nstatuses:\n  - Open\n  - 'Closed'\n");
        auto board = Reader().Read(project);
        return board ? static_cast<int>(board->Tasks.size()) : -1;
    };
    CHECK_EQ(1, count("planning/todo"));
    CHECK_EQ(0, count("nothing"));
    CHECK_EQ(-1, count("../outside"));
    CHECK_EQ(-1, count("planning/../../outside"));
    CHECK_EQ(-1, count("C:/Windows"));

    // Written anew, moved away: seen the next time.
    count("planning/todo");
    Reader reader;
    CHECK(reader.Read(project)->Statuses == (std::vector<std::wstring>{ L"Open", L"Closed" }));
    place.Write(L"project\\planning\\todo\\tasks\\t-1.md", "---\nid: T-1\ntitle: Another\n---\n");
    CHECK_EQ(std::wstring(L"Another"), reader.Read(project)->Tasks[0].Title);
    fs::remove(place.Folder / L"project\\planning\\todo\\tasks\\t-1.md");
    CHECK(reader.Read(project)->Tasks.empty());
}
