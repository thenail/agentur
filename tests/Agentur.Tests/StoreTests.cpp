#include "Test.h"
#include "Recording.h"
#include "Chat/Shorten.h"
#include "Store/Store.h"
#include "sqlite3.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace Agentur::Core;
using namespace Agentur::Core::Store;
using Database = Agentur::Core::Store::Store;

namespace
{
    struct Place
    {
        std::filesystem::path Folder = std::filesystem::temp_directory_path() / (L"agentur-store-" + std::to_wstring(GetCurrentProcessId()));
        Place() { std::filesystem::create_directories(Folder); }
        ~Place() { std::error_code e; std::filesystem::remove_all(Folder, e); }
        std::wstring Path() const { return (Folder / L"agentur.db").wstring(); }
    };

    Chat::Item Said(std::wstring id, std::wstring text, Chat::Kind kind = Chat::Kind::Answer, Chat::State state = Chat::State::Done)
    {
        Chat::Item item;
        item.Id = std::move(id);
        item.Kind = kind;
        item.State = state;
        item.Text = std::move(text);
        item.Started = 1000;
        return item;
    }
    size_t Found(Database& store, wchar_t const* text) { return store.Search(Query::Parse(text), 20).size(); }
}

TEST(Store_KeepsWhatItIsGiven)
{
    Place place;
    ConversationRecord c;
    {
        Database store(place.Path());
        auto project = store.ProjectFor(L"C:\\Dev\\Demo");
        CHECK_EQ(store.ProjectFor(L"c:\\dev\\DEMO").Id, project.Id);
        project.Position = 2;
        project.Closed = true;
        store.Put(project);
        c.Id = L"c1";
        c.Agent = L"copilot";
        c.Project = project.Id;
        c.Folder = L"C:\\Dev\\Demo";
        c.Title = L"R\x00E4kna \x4F60";
        c.Mode = L"plan";
        c.Used = 1798233245123;
        c.Unread = c.Ran = c.Pinned = true;
        c.HistoryTo = 5'000'000'000;
        store.Put(c);
        store.PutDraft(L"", L"half a");
        store.PutDraft(L"c1", L"x");
        Agentur::Core::Agents::Message with(L"");
        with.Files = { { L"a.png", L"C:\\a.png", true } };
        store.PutDraft(L"c2", with);
        store.PutWaiting(L"c1", { L"one", L"gone" });
        store.PutWaiting(L"c1", { L"one", with });
        store.PutWaiting(L"c2", { L"x" });
        store.PutWaiting(L"c2", {});
        store.PutDraft(L"c1", L"");
        store.PutRoom(L"m", 200000);
        store.Put(WorktreeRecord{ L"C:\\W\\a", L"C:\\Dev\\Demo", L"agentur/a", L"abc" });
        store.Put(WorktreeRecord{ L"C:\\W\\b", L"C:\\Dev\\Demo", L"agentur/b", L"abc" });
        store.Put(WorktreeRecord{ L"C:\\W\\c", L"C:\\Dev\\Demo", L"main", L"abc", false });
        store.RemoveWorktree(L"c:\\w\\A");
    }
    Database store(place.Path());
    CHECK(store.Worktrees() == (std::vector<WorktreeRecord>{ { L"C:\\W\\b", L"C:\\Dev\\Demo", L"agentur/b", L"abc" }, { L"C:\\W\\c", L"C:\\Dev\\Demo", L"main", L"abc", false } }));
    CHECK(store.Conversations() == std::vector<ConversationRecord>{ c });
    CHECK(store.Projects().size() == 1 && store.Projects()[0].Closed && store.Projects()[0].Position == 2);
    auto drafts = store.Drafts();
    CHECK(drafts.size() == 2 && drafts[L""].Text == L"half a" && drafts[L"c2"].Files.at(0).Picture);
    auto waiting = store.Waiting();
    CHECK(waiting.size() == 1 && waiting[L"c1"].size() == 2 && waiting[L"c1"][0].Text == L"one" && waiting[L"c1"][1].Files.size() == 1);
    CHECK_EQ(store.Rooms()[L"m"], 200000.0);
}

TEST(Store_ItemsComeInPages)
{
    Place place;
    Database store(place.Path());
    for (int i = 1; i <= 10; ++i) store.PutItem(L"c", Said(L"i" + std::to_wstring(i), L"text"));
    // Changed where it is.
    store.PutItem(L"c", Said(L"i3", L"other"));
    store.RemoveItem(L"c", L"i9");

    auto last = store.ItemsBefore(L"c", 0, 4);
    CHECK_EQ(last.Items.size(), size_t{ 4 });
    CHECK_EQ(last.Items.front().Id, std::wstring(L"i6"));
    CHECK_EQ(last.Items.back().Id, std::wstring(L"i10"));
    CHECK(last.Before && !last.After);
    auto first = store.ItemsBefore(L"c", last.From, 100);
    CHECK_EQ(first.Items.size(), size_t{ 5 });
    CHECK_EQ(first.Items[2].Text, std::wstring(L"other"));
    CHECK(!first.Before && first.After);
    auto next = store.ItemsAfter(L"c", first.To, 2);
    CHECK_EQ(next.Items.back().Id, std::wstring(L"i7"));
    CHECK(next.Before && next.After);
    CHECK(store.ItemsBefore(L"none", 0, 4).Items.empty());
}

TEST(Store_Searches)
{
    Place place;
    Database store(place.Path());
    store.PutItem(L"a", Said(L"1", L"The parser loses its last token.", Chat::Kind::Answer, Chat::State::Running));
    CHECK_EQ(Found(store, L"parser"), size_t{ 0 });
    store.PutItem(L"a", Said(L"1", L"The parser loses its last token."));
    store.PutItem(L"a", Said(L"1", L"The parser loses its last token."));
    auto edit = Said(L"2", L"", Chat::Kind::Activity);
    edit.Name = L"Edit";
    edit.Input = Json::Value::MakeObject();
    edit.Input.Set(L"file_path", L"C:\\Dev\\Demo\\Strings.cpp");
    store.PutItem(L"a", edit);
    store.Index(L"b", { { L"@100", 5000, false, L"En annan r\x00E4kning med parser" } }, 400);

    CHECK_EQ(Found(store, L"parser"), size_t{ 2 });
    CHECK_EQ(Found(store, L"pars"), size_t{ 2 }); // as it is typed
    CHECK_EQ(Found(store, L"parser token"), size_t{ 1 });
    CHECK_EQ(Found(store, L"\"last parser\""), size_t{ 0 });
    CHECK_EQ(Found(store, L"rakning"), size_t{ 1 });
    CHECK_EQ(Found(store, L"file:strings.cpp"), size_t{ 1 });
    CHECK_EQ(Found(store, L"parser file:strings"), size_t{ 1 });
    CHECK_EQ(Found(store, L"strings"), size_t{ 0 }); // a file is asked for
    // The search's own language does nothing.
    CHECK_EQ(Found(store, L"parser OR* NEAR( -\"\" ' ) ^"), size_t{ 0 });
    CHECK_EQ(Found(store, L"\"\" - *"), size_t{ 0 });
    auto match = store.Search(Query::Parse(L"token"), 5).at(0);
    CHECK_EQ(match.Place, std::wstring(L"1"));
    CHECK(match.Text.find(L"\x2token\x3") != std::wstring::npos);
    CHECK_EQ(store.Indexed(L"b"), 400LL);

    store.RemoveItem(L"a", L"1");
    CHECK_EQ(Found(store, L"token"), size_t{ 0 });
    CHECK_EQ(Found(store, L"file:strings"), size_t{ 1 });
}

TEST(Store_AllOrNothing)
{
    Place place;
    Database store(place.Path());
    try
    {
        store.Together([&]
        {
            store.PutDraft(L"a", L"x");
            store.Together([&] { store.PutDraft(L"b", L"x"); });
            throw 1;
        });
    }
    catch (int) {}
    CHECK(store.Drafts().empty());
    store.PutDraft(L"a", L"x");
    CHECK_EQ(store.Drafts().size(), size_t{ 1 });
}

TEST(Query_KnowsItsConditions)
{
    auto query = Query::Parse(L"one \"two three\" project:\"My app\" IS:waiting after:2026-12-24 std::map before:soon file:a.cpp");
    CHECK(query.Words == (std::vector<std::wstring>{ L"one", L"two three", L"std::map", L"before:soon" }));
    CHECK_EQ(query.Project, std::wstring(L"My app"));
    CHECK(query.Waiting && !query.Working && query.After > 0 && !query.Before);
    CHECK(query.Files == std::vector<std::wstring>{ L"a.cpp" });
    CHECK(Query::Parse(L"   ").Empty());
    CHECK(Query::Parse(L"is:working").HasConditions());
}

TEST(Store_TakesOverTheFirstVersion)
{
    Place place;
    ConversationRecord c;
    {
        Database store(place.Path());
        c.Id = L"c1";
        c.Project = store.ProjectFor(L"C:\\Dev\\Demo").Id;
        c.Folder = L"C:\\Dev\\Demo";
        c.Title = L"From before";
        store.Put(c);
        store.PutItem(L"c1", Said(L"a", L"still here"));
    }
    {
        Database store(place.Path());
        CHECK(store.Projects()[0].Hidden);
        auto added = store.ProjectFor(L"C:\\Dev\\Added");
        added.Hidden = false;
        added.Position = -1;
        store.Put(added);
        auto found = store.ProjectFor(L"C:\\Dev\\Found");
        found.Hidden = false;
        store.Put(found);
        // Where it stood when all had a place.
        auto placed = store.ProjectFor(L"C:\\Dev\\Placed");
        placed.Position = 3;
        store.Put(placed);
    }
    // As it was before there were several agents.
    sqlite3* db{};
    CHECK_EQ(SQLITE_OK, sqlite3_open(Json::ToUtf8(place.Path()).c_str(), &db));
    auto done = sqlite3_exec(db, "ALTER TABLE conversation DROP COLUMN agent; ALTER TABLE draft DROP COLUMN files; DROP TABLE waiting; "
                             "ALTER TABLE project DROP COLUMN cpu_limit; ALTER TABLE project DROP COLUMN memory_limit; ALTER TABLE project DROP COLUMN full_speed; ALTER TABLE project DROP COLUMN folders; ALTER TABLE project DROP COLUMN instructions; ALTER TABLE project DROP COLUMN servers; DROP TABLE worktree; DROP TABLE reply; DROP TABLE counted; DROP TABLE deleted; DROP TABLE choices; DROP TABLE terminal; PRAGMA user_version = 1;", nullptr, nullptr, nullptr);
    sqlite3_close(db);
    CHECK_EQ(SQLITE_OK, done);
    for (int time = 0; time < 2; ++time)
    {
        Database store(place.Path());
        CHECK(store.Conversations() == std::vector<ConversationRecord>{ c });
        CHECK_EQ(std::wstring(L"claude"), store.Conversations()[0].Agent);
        CHECK_EQ(size_t(1), Found(store, L"still"));
        CHECK(store.Drafts().empty() && store.Waiting().empty());
        CHECK_EQ(0, store.Projects()[0].CpuLimit);
        // Only what the user had added is still on the left side.
        CHECK(store.Projects()[0].Hidden && !store.Projects()[1].Hidden && store.Projects()[2].Hidden);
        // Nobody has chosen a favorite yet.
        CHECK_EQ(-1, store.Projects()[3].Position);
    }
}

TEST(Store_KeepsTheBeginningOfLongOutput)
{
    Place place;
    Database store(place.Path());
    auto text = [&](wchar_t const* id) { return store.Item(L"c", id)->Text; };

    // As long as it may be: all of it.
    auto item = Said(L"whole", std::wstring(Chat::MostOutput, L'a'), Chat::Kind::Activity);
    item.Name = L"Bash";
    store.PutItem(L"c", item);
    CHECK(text(L"whole") == item.Text && store.Item(L"c", L"whole")->Details.IsNull());

    // Two bytes each, and none of them cut in half.
    item.Id = L"long";
    item.Text = L"a";
    for (size_t i = 0; i < Chat::MostOutput; ++i) item.Text += L"\xD83C\xDF31";
    store.PutItem(L"c", item);
    CHECK_EQ(Chat::MostOutput - 1, text(L"long").size());
    CHECK_EQ(4.0 * (Chat::MostOutput - (Chat::MostOutput - 2) / 2), store.Item(L"c", L"long")->Details.Find(L"cut")->AsNumber().value());
    // Kept again as it was read, it says the same.
    auto again = *store.Item(L"c", L"long");
    store.PutItem(L"c", again);
    CHECK(Json::WriteCompact(store.Item(L"c", L"long")->Details) == Json::WriteCompact(again.Details));

    // In what it answered; half of some data would be shown as signs.
    item.Id = L"data";
    item.Text.clear();
    item.Output = Json::Value::MakeObject();
    item.Output.Set(L"stdout", L"[\"" + std::wstring(Chat::MostOutput, L'b') + L"\"]");
    item.Output.Set(L"code", 1);
    store.PutItem(L"c", item);
    auto kept = *store.Item(L"c", L"data");
    CHECK(Json::TextOf(kept.Output, L"stdout").empty() && kept.Output.Find(L"code")->AsInt() == 1);
    CHECK(kept.Details.Find(L"cut")->AsNumber().value() > Chat::MostOutput);

    // What was said, and what was done to a file, are not output.
    store.PutItem(L"c", Said(L"said", std::wstring(Chat::MostOutput + 9, L'c')));
    CHECK_EQ(Chat::MostOutput + 9, text(L"said").size());
}

TEST(Store_TellsWhatWasAllowed)
{
    Place place;
    Database store(place.Path());
    store.Log(L"c1", 1000, L"Bash", LR"({"command":"npm test"})", L"allow");
    store.Log(L"c1", 3000, L"Write", LR"({"file_path":"a.txt","content":")" + std::wstring(5000, L'x') + LR"("})", L"deny");
    store.Log(L"c2", 2000, L"AskUserQuestion", L"{}", L"");
    auto all = store.Logged(10);
    CHECK_EQ(size_t(2), all.size());
    CHECK_EQ(std::wstring(L"deny"), all[0].Answer);
    CHECK(Json::TextOf(all[0].Input, L"content").size() == 400 && Json::TextOf(all[0].Input, L"file_path") == L"a.txt");
    CHECK_EQ(size_t(5000), Json::TextOf(store.Logged(all[0].Number)->Input, L"content").size());
    CHECK_EQ(std::wstring(L"npm test"), Json::TextOf(all[1].Input, L"command"));
    CHECK(store.Logged(1).size() == 1 && !store.Logged(99ll));
}

TEST(Store_ClearedKeepsNoWords)
{
    Place place;
    {
        Database store(place.Path());
        auto project = store.ProjectFor(L"C:\\Dev\\Demo");
        project.CpuLimit = 50;
        store.Put(project);
        store.Put(WorktreeRecord{ L"C:\\W\\a", L"C:\\Dev\\Demo", L"agentur/a", L"abc" });
        ConversationRecord c;
        c.Id = L"c1";
        c.Project = project.Id;
        c.Folder = L"C:\\Dev\\Demo";
        c.Title = L"Zebrafinch";
        store.Put(c);
        store.PutItem(L"c1", Said(L"i1", L"the zebrafinch sings"));
        store.PutDraft(L"c1", L"zebrafinch draft");
        store.PutWaiting(L"c1", { L"zebrafinch next" });
        CHECK_EQ(size_t(1), Found(store, L"sings"));
        store.Put(TerminalRecord{ L"t1:1", project.Id, 1, L"zebrafinch" });
        store.PutOutput(L"t1:1", L"the zebrafinch builds");
        store.Clear();
        CHECK(store.Terminals().empty());
        CHECK(store.Conversations().empty() && store.Drafts().empty() && store.Waiting().empty());
        CHECK_EQ(size_t(0), Found(store, L"sings"));
        CHECK(store.Projects().size() == 1 && store.Projects()[0].CpuLimit == 50 && store.Worktrees().size() == 1);
        // It can be used as before.
        store.Put(c);
    }
    // Nor are they left in the file.
    Database(place.Path()).Clear();
    for (auto const& each : std::filesystem::directory_iterator(place.Folder))
    {
        std::ifstream file(each.path(), std::ios::binary);
        std::string all((std::istreambuf_iterator<char>(file)), {});
        CHECK(all.find("ebrafinch") == std::string::npos);
    }
}

TEST(Store_KeepsTerminals)
{
    Place place;
    TerminalRecord a{ L"t1:1", 1, 1, L"node :3000", false, L"start server", L"C:\\Dev\\Demo", 5, 7, false, false, L"c3" };
    TerminalRecord b{ L"t1:2", 1, 2, L"Mine", true, L"", L"C:\\", 6, 6, true, true, L"" };
    {
        Database store(place.Path());
        store.Put(b);
        store.Put(a);
        store.PutOutput(a.Id, L"\x1b[0;32mgr\u00f6n\x1b[0m\r\n");
        a.Title = L"node";
        // Changed, it still has what it wrote.
        store.Put(a);
    }
    Database store(place.Path());
    CHECK(store.Terminals() == (std::vector<TerminalRecord>{ a, b }));
    CHECK_EQ(std::wstring(L"\x1b[0;32mgr\u00f6n\x1b[0m\r\n"), store.Output(a.Id));
    CHECK(store.Output(b.Id).empty() && store.Output(L"none").empty());
    store.DeleteTerminal(a.Id);
    CHECK(store.Terminals() == std::vector<TerminalRecord>{ b });
    CHECK(store.Output(a.Id).empty());
}

TEST(Store_OneIsDeletedAndTheOthersStay)
{
    Place place;
    Database store(place.Path());
    auto project = store.ProjectFor(L"C:\\Dev\\Demo");
    ConversationRecord a, b;
    a.Id = L"c1", b.Id = L"c2";
    a.SessionId = L"session-1";
    a.Project = b.Project = project.Id;
    for (auto const& each : { a, b })
    {
        store.Put(each);
        store.PutItem(each.Id, Said(L"i", L"zebrafinch"));
        store.PutDraft(each.Id, L"x");
        store.PutWaiting(each.Id, { L"y" });
        store.Log(each.Id, 1, L"Bash", L"{}", L"allow");
        store.Count(each.Id, each.Id, 10, { { L"m" + each.Id, 1766750400000.0, L"claude-opus-5-6", L"high", 1, 0, 0, 5 } });
    }
    store.Delete(a);
    CHECK(store.Conversations() == std::vector<ConversationRecord>{ b });
    CHECK(store.Drafts().size() == 1 && store.Waiting().size() == 1 && store.Logged(9).size() == 1 && !store.Item(L"c1", L"i") && store.Item(L"c2", L"i"));
    CHECK(store.Deleted() == (std::map<std::wstring, std::wstring>{ { L"c1", L"session-1" } }));
    // What the search had begun to read of it does not come after.
    store.Index(L"c1", { { L"@0", 1, false, L"zebrafinch" } }, 5);
    CHECK_EQ(size_t(1), Found(store, L"zebrafinch"));
    CHECK_EQ(store.Indexed(L"c1"), 0LL);
    // The project has used the tokens all the same.
    double output = 0;
    bool told = false;
    for (auto const& each : store.Tokens({}, project.Id))
    {
        output += each.Output;
        told |= each.Of == Agentur::Core::Usage::Deleted;
    }
    CHECK(output == 10 && told);
    store.Clear();
    CHECK(store.Deleted().empty());
}

TEST(Store_TokensByModelAndEffort)
{
    Place place;
    Database store(place.Path());
    auto project = store.ProjectFor(L"C:\\Dev\\Demo");
    for (auto id : { L"a", L"b" })
    {
        ConversationRecord c;
        c.Id = id;
        c.Project = project.Id;
        store.Put(c);
    }
    auto noon = 1766750400000.0; // 2025-12-26 12:00 UTC
    store.Count(L"a", L"a.jsonl", 10, { { L"m1", noon, L"claude-opus-5-6", L"high", 1, 2, 3, 4 }, { L"m1", noon, L"claude-opus-5-6", L"high", 1, 2, 3, 9 },
                                        { L"m2", noon, L"claude-opus-5-6", L"low", 1, 0, 0, 1 } });
    // A copy has the same replies.
    store.Count(L"b", L"b.jsonl", 20, { { L"m1", noon, L"claude-opus-5-6", L"high", 1, 2, 3, 9 }, { L"m3", noon, L"claude-opus-5-6", L"high", 10, 0, 0, 10 } });
    CHECK_EQ(store.Counted(L"b.jsonl"), 20ll);
    auto one = store.Tokens(L"a", 0);
    CHECK_EQ(one.size(), size_t{ 2 });
    CHECK(one[0].Effort == L"high" && one[0].Input == 6 && one[0].Cached == 3 && one[0].Output == 9);
    CHECK_EQ(store.Tokens({}, project.Id).size(), size_t{ 3 });
    auto totals = store.Totals();
    CHECK(totals.size() == 2 && totals[L"a"] == std::pair(7.0, 10.0) && totals[L"b"] == std::pair(10.0, 10.0));
    CHECK(store.Totals(L"b") == decltype(totals)({ { L"b", { 10.0, 10.0 } } }));
    // Only projects that are on the left side.
    CHECK(store.Tokens({}, 0).empty());
    project.Hidden = false;
    store.Put(project);
    auto all = store.Tokens({}, 0);
    CHECK_EQ(all.size(), size_t{ 2 });
    CHECK(all[0].Output == 19 && all[0].Of == std::to_wstring(project.Id));

    using namespace Agentur::Core::Usage;
    CHECK_EQ(ModelName(L"claude-opus-5-6"), std::wstring(L"Opus 5.6"));
    CHECK_EQ(ModelName(L"claude-haiku-4-5-20251001"), std::wstring(L"Haiku 4.5"));
    TokenPage page{ all, { { std::to_wstring(project.Id), L"Demo" } }, L"Projects", L"project:", 7, false };
    auto say = Recording::English().Say;
    auto view = TokenView(page, noon, say, L"en-US");
    CHECK_EQ(view.Find(L"charts")->Items().size(), size_t{ 1 });
    CHECK_EQ(view.Find(L"charts")->Items()[0].Find(L"points")->Items().size(), size_t{ 7 });
    CHECK_EQ(view.Find(L"tables")->Items().size(), size_t{ 2 });
    auto cells = view.Find(L"tables")->Items()[0].Find(L"rows")->Items()[0].Find(L"cells")->Items();
    CHECK_EQ(cells[0].AsString().value_or(L""), std::wstring(L"Opus 5.6"));
    CHECK_EQ(cells[1].AsString().value_or(L""), std::wstring(L"High"));
    CHECK_EQ(cells[4].AsString().value_or(L""), std::wstring(L"19"));
    // A line for each model and effort, of all that was read and written.
    page.All.push_back(all[0]);
    page.All.back().Effort = L"max";
    page.All.back().Input = 41'000'000;
    auto graph = TokenView(page, noon, say, L"en-US").Find(L"charts")->Items();
    CHECK_EQ(graph.size(), size_t{ 1 });
    auto lines = graph[0].Find(L"lines")->Items();
    CHECK_EQ(lines.size(), size_t{ 3 });
    CHECK_EQ(Agentur::Core::Json::TextOf(lines[0], L"name"), std::wstring(L"Opus 5.6 \x00B7 Max"));
    CHECK_EQ(Agentur::Core::Json::TextOf(lines[0], L"text"), std::wstring(L"41M"));
    auto scale = graph[0].Find(L"scale")->Items();
    CHECK(scale.front().AsString().value_or(L"") == L"0" && scale.back().AsString().value_or(L"") == L"60M" && scale.size() == 4);
    auto last = graph[0].Find(L"points")->Items()[6];
    CHECK_EQ(Agentur::Core::Json::TextOf(last, L"label"), std::wstring(L"December 26"));
    CHECK_EQ(last.Find(L"texts")->Items()[0].AsString().value_or(L""), std::wstring(L"41M"));
    CHECK_EQ(last.Find(L"values")->Items()[1].AsNumber().value_or(0) + last.Find(L"values")->Items()[2].AsNumber().value_or(0), 37.0);
    // Each day has all until then.
    page.All.back().Day = L"2025-12-24";
    auto added = TokenView(page, noon, say, L"en-US").Find(L"charts")->Items();
    auto days = added[0].Find(L"points")->Items();
    CHECK_EQ(days[3].Find(L"values")->Items()[0].AsNumber().value_or(-1), 0.0);
    for (auto day : { 4, 5, 6 }) CHECK_EQ(days[day].Find(L"texts")->Items()[0].AsString().value_or(L""), std::wstring(L"41M"));
    page.All.pop_back();
    // Longer ago than is asked for; and all of it by month after three.
    CHECK(TokenView(page, noon + 40 * 86400000.0, say, L"en-US").Find(L"nothing"));
    page.Days = 0;
    CHECK_EQ(TokenView(page, noon + 120 * 86400000.0, say, L"en-US").Find(L"charts")->Items()[0].Find(L"points")->Items().size(), size_t{ 5 });
}
