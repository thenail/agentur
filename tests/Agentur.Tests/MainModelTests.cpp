#include "Test.h"
#include "Recording.h"
#include "Times.h"
#include "Ui/MainModel.h"
#include "Central.h"
#include "Ui/Visited.h"

#include <algorithm>

using namespace Agentur::Core;
using namespace Agentur::Core::Ui;
using Kind = Row::Kind;

namespace
{
    double const Now = Time::Parse(L"2026-12-25T12:00:00Z");
    constexpr double Day = 24 * 60 * 60 * 1000.0;

    Json::Value Conversation(std::wstring id, int project, double days, wchar_t const* state = L"idle")
    {
        auto value = Json::Value::MakeObject();
        value.Set(L"title", L"About " + id);
        value.Set(L"id", std::move(id));
        value.Set(L"project", project);
        value.Set(L"folder", L"C:\\Dev\\Somewhere");
        value.Set(L"used", Now - days * Day);
        value.Set(L"state", state);
        return value;
    }

    struct Given
    {
        std::vector<Json::Value> Conversations;
        std::vector<Project> Projects{ { 1, L"C:\\Dev\\One" }, { 2, L"C:\\Dev\\Two" } };
        MainModel Model;

        std::vector<Row> Whole()
        {
            Model.SetConversations(Conversations);
            Model.SetProjects(Projects);
            return Model.Rows(Now, Recording::English().Say, L"en-US");
        }
        /// The projects: without what is unread, which is above them.
        std::vector<Row> Rows()
        {
            auto rows = Whole();
            std::erase_if(rows, [](auto const& row) { return row.Unread; });
            return rows;
        }
        std::wstring Order() { return Order(Rows()); }
        std::wstring Order(std::vector<Row> const& rows)
        {
            std::wstring all;
            for (auto const& row : rows) all += row.Is == Kind::Heading ? L"[" + row.Title + L"] " : row.Unread && row.Is == Kind::Conversation ? L"!" + row.Id + L" " : row.Is == Kind::Line ? L"- " : row.Is == Kind::Place ? L"* " : (row.Is == Kind::Project ? L"#" : row.Is == Kind::More ? L"+" : row.Is == Kind::MoreProjects ? L"~" : L"") + row.Id + L" ";
            return all;
        }
    };
}

TEST(Main_NeedsYouThenPinnedThenLatest)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 3), Conversation(L"b", 1, 2), Conversation(L"c", 1, 4, L"waiting"), Conversation(L"d", 1, 5), Conversation(L"e", 2, 1) };
    given.Conversations[3].Set(L"pinned", true);
    CHECK_EQ(given.Order(), std::wstring(L"#1 c d b a #2 e "));
    auto rows = given.Rows();
    CHECK_EQ(rows[5].Title, std::wstring(L"Two"));
    CHECK_EQ(rows[6].Second, std::wstring(L"Yesterday"));
    CHECK_EQ(rows[1].Second, std::wstring(L"Needs you"));
    given.Conversations.push_back(Conversation(L"q", 1, 9, L"queued"));
    CHECK_EQ(given.Order(), std::wstring(L"#1 c d b a q #2 e "));
    CHECK_EQ(given.Rows()[5].Second, std::wstring(L"Waiting for its turn"));
    given.Conversations.pop_back();
}

TEST(Main_SaysWhatThePhoneCanReach)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"b", 1, 2) };
    given.Conversations[0].Set(L"phone", L"on");
    auto rows = given.Rows();
    CHECK_EQ(rows[1].Labels.size(), size_t{ 1 });
    CHECK_EQ(rows[1].Labels[0], std::wstring(L"Remote"));
    CHECK(rows[2].Labels.empty());
}

TEST(Main_GitOnTheLeft)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1) };
    given.Conversations[0].Set(L"worktree", L"agentur/a");
    given.Model.SetFiles({ { 1, 3 }, { 2, 0 } });
    auto rows = given.Rows();
    CHECK(rows[0].Files.find(L"3") != std::wstring::npos);
    CHECK_EQ(rows[1].Labels.size(), size_t{ 1 });
    for (auto const& row : rows)
        if (row.Id == L"2") CHECK(row.Files.empty());
}

TEST(Main_SyncWhenNothingToCommit)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"b", 2, 1) };
    MainModel::Apart apart;
    apart.Now.Ahead = 2;
    apart.Now.Behind = 1;
    given.Model.SetFiles({ { 1, 0 }, { 2, 3 } });
    given.Model.SetApart({ { 1, apart }, { 2, apart } });
    auto project = [&](wchar_t const* id)
    {
        for (auto const& row : given.Rows())
            if (row.Is == Kind::Project && row.Id == id) return row;
        return Row{};
    };
    CHECK_EQ(project(L"1").Sync, std::wstring(L"Sync 2\x2191 1\x2193"));
    CHECK(project(L"1").Spoken.find(L"2 commits to push") != std::wstring::npos);
    // What is to be committed comes first.
    CHECK(project(L"2").Sync.empty());
    CHECK(!project(L"2").Files.empty());
    apart.Syncing = true;
    given.Model.SetApart({ { 1, apart } });
    CHECK_EQ(project(L"1").Sync, std::wstring(L"Syncing"));
    CHECK(project(L"1").Syncing);
    given.Model.SetApart({ { 1, {} } });
    CHECK(project(L"1").Sync.empty());
}

TEST(Main_FiveAndThenMore)
{
    Given given;
    for (int i = 0; i < 9; ++i) given.Conversations.push_back(Conversation(std::to_wstring(i), 1, i));
    given.Conversations[8] = Conversation(L"8", 1, 8, L"working");
    CHECK_EQ(given.Order(), std::wstring(L"#1 0 1 2 3 4 8 +1 "));
    CHECK_EQ(given.Rows().back().Title, std::wstring(L"3 more"));
    given.Model.Select(L"6");
    CHECK_EQ(given.Order(), std::wstring(L"#1 0 1 2 3 4 6 8 +1 "));
    given.Model.ShowMore(1);
    CHECK_EQ(given.Order(), std::wstring(L"#1 0 1 2 3 4 5 6 7 8 "));
}

TEST(Main_TheNewOneOnShowHasARow)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"b", 1, 2), Conversation(L"n", 2, 0, L"working") };
    given.Conversations[2].Set(L"title", L"");
    given.Conversations[2].Set(L"agent", L"copilot");
    // Not while another is on show.
    CHECK_EQ(given.Order(), std::wstring(L"#1 a b "));
    given.Model.Select(L"n");
    CHECK_EQ(given.Order(), std::wstring(L"#1 a b #2 n "));
    auto rows = given.Rows();
    CHECK(rows[4].Blank);
    CHECK_EQ(rows[4].Title, std::wstring(L"New conversation"));
    CHECK(rows[4].When.empty() && rows[4].Labels.empty());
    CHECK(!rows[1].Blank);
    // First in its project, and there in a closed one too.
    given.Conversations[2].Set(L"project", 1);
    CHECK_EQ(given.Order(), std::wstring(L"#1 n a b "));
    given.Projects[0].Closed = true;
    CHECK_EQ(given.Order(), std::wstring(L"#1 n "));
    CHECK(given.Rows()[0].Shows == Sign::None);
    // Never among what is unread.
    given.Conversations[2].Set(L"unread", true);
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"#1 n "));
}

TEST(Main_OldProjectsAreFoldedAway)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"b", 2, 31) };
    CHECK_EQ(given.Order(), std::wstring(L"#1 a ~projects "));
    given.Model.ToggleOldProjects();
    CHECK_EQ(given.Order(), std::wstring(L"#1 a ~projects #2 b "));
    given.Model.ToggleOldProjects();
    // A favorite, chosen, or something going on in it: never old.
    given.Projects[1].Position = 1;
    CHECK_EQ(given.Order(), std::wstring(L"#2 b - #1 a "));
    given.Projects[1].Position = 0;
    given.Model.Select(L"b");
    CHECK_EQ(given.Order(), std::wstring(L"#1 a #2 b "));
}

TEST(Main_AllProjectsIsNotInTheList)
{
    Given given;
    given.Projects.push_back({ 3, Agentur::Core::Central::Folder() });
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"c", 3, 4), Conversation(L"d", 3, 2, L"working") };
    CHECK_EQ(given.Order(), std::wstring(L"#1 a "));
    auto all = given.Model.AllProjects(Recording::English().Say);
    CHECK_EQ(all.Title, std::wstring(L"All projects"));
    CHECK(all.Id == L"3" && all.Shows == Sign::Working);
    CHECK_EQ(given.Model.LatestForAll(), std::wstring(L"d"));
    given.Conversations.resize(1);
    CHECK(given.Model.LatestForAll().empty());
}

TEST(Main_WhatIsUnreadIsFirst)
{
    Given given;
    given.Projects.push_back({ 3, Agentur::Core::Central::Folder() });
    given.Conversations = { Conversation(L"a", 1, 3), Conversation(L"b", 2, 1), Conversation(L"c", 3, 2), Conversation(L"d", 2, 5, L"waiting"), Conversation(L"e", 1, 4, L"working") };
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"[Unread] !d - #1 a e #2 d b "));
    for (auto i : { 0, 2, 4 }) given.Conversations[i].Set(L"unread", true);
    // The one that waits first, then the latest; what works is not done.
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"[Unread] !d !c !a - #1 a e #2 d b "));
    CHECK_EQ(given.Whole()[1].From, std::wstring(L"Two"));
    CHECK_EQ(given.Whole()[2].From, std::wstring(L"All projects"));

    // Opened from there it stays, read, until another is on show.
    given.Model.Hold(L"a");
    given.Model.Select(L"a");
    given.Conversations[0].Set(L"unread", false);
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"[Unread] !d !c !a - #1 a e #2 d b "));
    given.Model.Select(L"b");
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"[Unread] !d !c - #1 a e #2 d b "));

    // Hidden ones are not there, nor those in a project that is.
    given.Conversations[2].Set(L"hidden", true);
    given.Projects[1].Hidden = true;
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"#1 a e "));
}

TEST(Main_ManyUnreadAreCut)
{
    Given given;
    for (int i = 0; i < 8; ++i)
    {
        given.Conversations.push_back(Conversation(std::to_wstring(i), 1, i + 1));
        given.Conversations.back().Set(L"unread", true);
    }
    given.Projects[0].Closed = true;
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"[Unread] !0 !1 !2 !3 !4 +unread - #1 "));
    given.Model.ShowMore(0);
    CHECK_EQ(given.Order(given.Whole()), std::wstring(L"[Unread] !0 !1 !2 !3 !4 !5 !6 !7 - #1 "));
}

TEST(Main_AnAddedProjectIsShownThoughEmpty)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 0) };
    CHECK_EQ(given.Order(), std::wstring(L"#1 a "));
    given.Projects[1].Position = Project::Kept;
    CHECK_EQ(given.Order(), std::wstring(L"#1 a #2 "));
    // It stands by its name, however new it is.
    given.Conversations.push_back(Conversation(L"b", 2, -1));
    CHECK_EQ(given.Order(), std::wstring(L"#1 a #2 b "));
}

TEST(Main_ProjectsStandByName)
{
    Given given;
    given.Projects.clear();
    long long id = 0;
    for (auto name : { L"zebra", L"\x00D6rebro", L"Apple", L"\x00C4lv", L"site 10", L"\x00C5re", L"Site 2", L"banana" })
        given.Projects.push_back({ ++id, std::wstring(L"C:\\Dev\\") + name, Project::Kept });
    std::vector<std::wstring> names;
    for (auto const& each : given.Projects) names.push_back(each.Folder.substr(7));
    std::sort(names.begin(), names.end(), [](auto const& a, auto const& b) { return MainModel::Earlier(a, b, L"sv-SE"); });
    CHECK(names == (std::vector<std::wstring>{ L"Apple", L"banana", L"Site 2", L"site 10", L"zebra", L"\x00C5re", L"\x00C4lv", L"\x00D6rebro" }));
    std::wstring titles;
    for (auto const& row : given.Rows()) titles += row.Title.substr(0, 1) == L"\x00D6" || row.Title.substr(0, 1) == L"\x00C4" || row.Title.substr(0, 1) == L"\x00C5" ? L"" : row.Title + L" ";
    CHECK_EQ(titles, std::wstring(L"Apple banana Site 2 site 10 zebra "));
}

TEST(Main_FavoritesAreAboveTheLine)
{
    Given given;
    given.Projects = { { 1, L"C:\\a", Project::Kept }, { 2, L"C:\\b", 2 }, { 3, L"C:\\c", Project::Kept }, { 4, L"C:\\d", 1 } };
    given.Conversations = { Conversation(L"x", 2, 1) };
    CHECK_EQ(given.Order(), std::wstring(L"#4 #2 x - #1 #3 "));
    CHECK(given.Rows()[0].Favorite && !given.Rows()[4].Favorite);
    // There is somewhere to drop it already.
    given.Model.SetDragging(true);
    CHECK_EQ(given.Order(), std::wstring(L"#4 #2 x - #1 #3 "));
    given.Projects[1].Position = given.Projects[3].Position = Project::Kept;
    CHECK_EQ(given.Order(), std::wstring(L"* #1 #2 x #3 #4 "));
    given.Model.SetDragging(false);
    CHECK_EQ(given.Order(), std::wstring(L"#1 #2 x #3 #4 "));
    // The line is there also when nothing is below: that is where to drop.
    for (int i = 0; i < 4; ++i) given.Projects[i].Position = 4 - i;
    CHECK_EQ(given.Order(), std::wstring(L"#4 #3 #2 x #1 - "));
}

TEST(Main_WhereADraggedProjectLands)
{
    using Lands = MainModel::Lands;
    // The list begins at 50, and the favorites end at 300.
    std::vector<MainModel::Block> favorites{ { 1, 50, 100 }, { 2, 100, 140 }, { 3, 140, 290 } };
    auto at = [&](double y, long long dragged) { return MainModel::Landing(favorites, 50, 300, y, dragged); };
    CHECK(at(60, 3) == (Lands{ false, 1, 50 }));
    CHECK(at(10, 3) == (Lands{ false, 1, 50 }));
    CHECK(at(90, 3) == (Lands{ false, 2, 100 }));
    CHECK(at(280, 1) == (Lands{ false, 0, 290 }));
    // Before itself or just after is where it is.
    CHECK(!at(90, 2) && !at(130, 2) && !at(10, 1));
    // One from below the line, and back to there.
    CHECK(at(110, 9) == (Lands{ false, 2, 100 }));
    CHECK(!at(400, 9));
    CHECK(at(400, 2)->Out);
    // The first of all.
    CHECK(MainModel::Landing({}, 50, 86, 60, 9) == (Lands{ false, 0, 50 }));
    CHECK(MainModel::Landing({}, 50, 86, 20, 9) == (Lands{ false, 0, 50 }));
    CHECK(!MainModel::Landing({}, 50, 86, 100, 9));
    // Scrolled away: above the list is still before the first.
    std::vector<MainModel::Block> away{ { 1, -200, -100 }, { 2, -100, -20 } };
    CHECK(MainModel::Landing(away, 50, -10, 20, 9) == (Lands{ false, 1, 50 }));
    CHECK(!MainModel::Landing(away, 50, -10, 80, 9) && MainModel::Landing(away, 50, -10, 80, 2)->Out);
}

TEST(Main_HiddenOnesAreGone)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"b", 2, 1), Conversation(L"c", 2, 2) };
    given.Projects[0].Hidden = true;
    given.Conversations[1].Set(L"hidden", true);
    CHECK_EQ(given.Order(), std::wstring(L"#2 c "));
    given.Conversations[2].Set(L"hidden", true);
    CHECK_EQ(given.Order(), std::wstring(L""));
}

TEST(Main_AllOfAProjectWithTheHiddenOnesLast)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 3), Conversation(L"b", 1, 2), Conversation(L"c", 1, 1), Conversation(L"d", 2, 1), Conversation(L"e", 1, 1), Conversation(L"f", 1, 1) };
    given.Conversations[1].Set(L"hidden", true);
    // Its agent has it no more.
    given.Conversations[4].Set(L"hidden", true);
    given.Conversations[4].Set(L"lost", true);
    // Nothing has been said in it.
    given.Conversations[5].Set(L"title", L"");
    given.Rows();
    auto list = [&](long long project)
    {
        std::wstring all;
        auto groups = given.Model.List(project, Now, Recording::English().Say);
        for (auto const& group : groups.Items())
        {
            all += L"[" + Json::TextOf(group, L"name") + L"] ";
            for (auto const& row : group.Find(L"rows")->Items())
            {
                all += Json::TextOf(row, L"key") + L" (";
                for (auto const& tool : row.Find(L"tools")->Items()) all += Json::TextOf(tool, L"key") + L"; ";
                all += L") ";
            }
        }
        return all;
    };
    CHECK_EQ(list(1), std::wstring(L"[] c (hide c; delete c; ) a (hide a; delete a; ) [Hidden] b (show b; delete b; ) "));
    CHECK_EQ(list(2), std::wstring(L"[] d (hide d; delete d; ) "));
    CHECK_EQ(list(3), std::wstring(L""));
}

TEST(Main_ATerminalSpeaksForItsConversation)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"t", 1, 0, L"waiting") };
    given.Conversations[1].Set(L"hidden", true);
    given.Conversations[1].Set(L"terminal", L"1-1");
    auto terminal = Json::Value::MakeObject();
    terminal.Set(L"id", L"1-1");
    terminal.Set(L"project", 1);
    terminal.Set(L"name", L"Terminal 1");
    std::vector<Json::Value> terminals{ terminal };
    given.Model.SetTerminals(terminals);
    // No row of its own: the terminal's is on the left, and among what is unread.
    auto whole = given.Whole();
    CHECK(std::none_of(whole.begin(), whole.end(), [](auto const& row) { return row.Id == L"t"; }));
    CHECK_EQ(std::count_if(whole.begin(), whole.end(), [](auto const& row) { return row.Id == L"1-1"; }), ptrdiff_t{ 2 });
    auto rows = given.Rows();
    CHECK(rows[1].Is == Kind::Terminal);
    CHECK(rows[1].Shows == Sign::Waiting);
    CHECK_EQ(rows[1].Second, std::wstring(L"Needs you"));
    // Nor on its project's page, where the terminal can be hidden and deleted.
    auto groups = given.Model.List(1, Now, Recording::English().Say);
    CHECK_EQ(groups.Items().size(), size_t{ 1 });
    CHECK_EQ(groups.Items()[0].Find(L"rows")->Items().size(), size_t{ 2 });
    CHECK_EQ(Json::TextOf(groups.Items()[0].Find(L"rows")->Items()[0], L"key"), std::wstring(L"1-1"));
    CHECK_EQ(groups.Items()[0].Find(L"rows")->Items()[0].Find(L"tools")->Items().size(), size_t{ 2 });
    given.Projects[0].Closed = true;
    rows = given.Rows();
    CHECK_EQ(rows[0].Waiting, 1);
    CHECK(rows[0].Shows == Sign::Waiting);
}

TEST(Main_AClosedProjectSaysWhoWaits)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1, L"waiting") };
    CHECK_EQ(given.Rows()[0].Waiting, 0);
    given.Projects[0].Closed = true;
    auto row = given.Rows()[0];
    CHECK_EQ(row.Waiting, 1);
    CHECK_EQ(row.Spoken, std::wstring(L"One, 1 needs you"));
    // And has nothing under it.
    CHECK(given.Rows().size() == 1 || given.Rows()[1].Is != Agentur::Core::Ui::Row::Kind::Conversation);
}

TEST(Main_WordsAndBold)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 0, L"working"), Conversation(L"b", 1, 1), Conversation(L"c", 1, 2) };
    given.Conversations[0].Set(L"doing", L"Reading Strings.cpp");
    given.Conversations[1].Set(L"unread", true);
    given.Conversations[2].Set(L"failed", true);
    // Which agent, only where there are several, and not on the row, where the title needs the room.
    auto alone = given.Rows();
    CHECK(alone[1].Labels.empty() && alone[2].Labels.empty());
    CHECK_EQ(alone[1].Tip, std::wstring(L"About a\nReading Strings.cpp"));
    given.Conversations[1].Set(L"agent", L"copilot");
    auto rows = given.Rows();
    CHECK_EQ(rows[1].Second, std::wstring(L"Reading Strings.cpp"));
    CHECK_EQ(rows[1].Tip, std::wstring(L"About a\nReading Strings.cpp \x00B7 Claude"));
    CHECK_EQ(rows[1].When, std::wstring(L"now"));
    CHECK_EQ(rows[2].When, std::wstring(L"1d"));
    CHECK(rows[2].Bold && !rows[1].Bold);
    CHECK(rows[1].Labels.empty() && rows[2].Labels.empty());
    CHECK_EQ(rows[2].Spoken, std::wstring(L"About b, new answer, Yesterday, Copilot"));
    CHECK_EQ(rows[1].Spoken, std::wstring(L"About a, Reading Strings.cpp, Claude"));
    CHECK(rows[3].State == Showing::Failed);
}

TEST(Main_OneSignForWhatMattersMost)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1, L"waiting"), Conversation(L"b", 1, 2, L"working"), Conversation(L"c", 1, 3, L"queued"),
                            Conversation(L"d", 1, 4), Conversation(L"e", 1, 5, L"background"), Conversation(L"f", 2, 6, L"background"), Conversation(L"g", 2, 7) };
    for (int i : { 0, 1, 3, 4 }) given.Conversations[i].Set(L"unread", true);
    std::vector<Sign> signs;
    for (auto const& row : given.Rows()) if (row.Is == Kind::Conversation) signs.push_back(row.Shows);
    CHECK((signs == std::vector<Sign>{ Sign::Waiting, Sign::Working, Sign::Queued, Sign::Unread, Sign::Unread, Sign::Background, Sign::None }));
    given.Conversations[3].Set(L"failed", true);
    CHECK(given.Rows()[4].Shows == Sign::Failed);
    // Also one that another program runs.
    given.Conversations[6].Set(L"elsewhere", true);
    CHECK(given.Rows().back().Shows == Sign::None);
    given.Conversations[6].Set(L"elsewhereWorks", true);
    CHECK(given.Rows().back().Shows == Sign::Working);
    given.Conversations[6].Set(L"elsewhereWorks", false);
    given.Conversations[6].Set(L"elsewhereWaits", true);
    { auto rows = given.Rows(); CHECK(std::count_if(rows.begin(), rows.end(), [](auto const& row) { return row.Shows == Sign::Waiting; }) == 2); }
    given.Conversations[6].Set(L"elsewhereWaits", false);

    // An open project leaves it to its conversations; a closed one tells the first.
    CHECK(given.Rows()[0].Shows == Sign::None);
    given.Projects[0].Closed = given.Projects[1].Closed = true;
    auto rows = given.Rows();
    CHECK(rows[0].Shows == Sign::Waiting && rows[1].Shows == Sign::Background);
    CHECK(rows[1].Spoken.starts_with(L"Two, "));
}

TEST(Main_FavoritesAreMoved)
{
    Given given;
    given.Projects = { { 1, L"C:\\a", 1 }, { 2, L"C:\\b", 2 }, { 3, L"C:\\c", 3 }, { 4, L"C:\\d", Project::Kept }, { 5, L"C:\\e", 4 } };
    given.Projects[4].Hidden = true;
    given.Rows();
    using Ids = std::vector<long long>;
    CHECK(given.Model.Moved(3, 1) == (Ids{ 3, 1, 2 }));
    CHECK(given.Model.Moved(1, 0) == (Ids{ 2, 3, 1 }));
    CHECK(given.Model.Moved(4, 2) == (Ids{ 1, 4, 2, 3 }));
    CHECK(given.Model.Without(2) == (Ids{ 1, 3 }));
    CHECK(given.Model.Without(4) == (Ids{ 1, 2, 3 }));
    CHECK(given.Model.Nudged(2, -1) == (Ids{ 2, 1, 3 }));
    CHECK(given.Model.Nudged(1, -1) == (Ids{ 1, 2, 3 }));
}

TEST(Main_GoesBackTheWayItCame)
{
    struct Place
    {
        int Is{ 0 };
        bool Same(Place const& other) const { return Is == other.Is; }
    };
    Visited<Place> visited;
    auto all = [](Place const&) { return true; };
    CHECK(visited.Empty() && !visited.Back());

    // There and back again to the first is two steps, not none.
    visited.Leave({ 1 }, { 2 });
    visited.Leave({ 2 }, { 2 });
    visited.Leave({ 2 }, { 1 });
    visited.Keep(all, { 1 });
    CHECK_EQ(2, visited.Back()->Is);
    CHECK_EQ(1, visited.Back()->Is);
    CHECK(visited.Empty());

    // What has gone is passed over, and nothing leads to where one is.
    for (int i : { 1, 2, 1, 3 }) visited.Leave({ i }, { 9 });
    visited.Keep([](Place const& each) { return each.Is != 2; }, { 3 });
    CHECK_EQ(1, visited.Back()->Is);
    CHECK(visited.Empty());

    for (int i = 0; i < 60; ++i) visited.Leave({ i }, { i + 1 });
    int steps = 0;
    while (auto back = visited.Back())
    {
        ++steps;
        CHECK_EQ(60 - steps, back->Is);
    }
    CHECK_EQ(50, steps);
}

TEST(Main_HidesOlderButNotWhatIsPinnedOrBusy)
{
    Given given;
    given.Conversations = { Conversation(L"a", 1, 1), Conversation(L"b", 1, 2), Conversation(L"c", 1, 3), Conversation(L"d", 1, 4, L"working"),
                            Conversation(L"e", 1, 5), Conversation(L"f", 1, 6), Conversation(L"g", 2, 7) };
    given.Conversations[4].Set(L"pinned", true);
    given.Conversations[5].Set(L"hidden", true);
    given.Whole();
    CHECK(given.Model.Older(L"b") == std::vector<std::wstring>{ L"c" });
    CHECK(given.Model.Older(L"a") == (std::vector<std::wstring>{ L"b", L"c" }));
    CHECK(given.Model.Older(L"c").empty());
    CHECK(given.Model.Older(L"nobody").empty());
}
