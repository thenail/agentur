#include "Test.h"
#include "Chat/Describe.h"
#include "Git/Chores.h"
#include "Git/Git.h"
#include "Git/View.h"
#include "Json.h"

using namespace Agentur::Core;
using namespace Agentur::Core::Git;
using namespace std::string_view_literals;
using Json::TextOf;
using Json::Value;

namespace
{
    Chat::Say Keys()
    {
        return [](wchar_t const* key, std::initializer_list<std::wstring_view> values)
        {
            std::wstring text = key;
            for (auto value : values) text += L"|" + std::wstring(value);
            return text;
        };
    }

    Chat::Item Call(wchar_t const* tool, wchar_t const* input, wchar_t const* output = L"{}")
    {
        Chat::Item item;
        item.Kind = Chat::Kind::Activity;
        item.State = Chat::State::Done;
        item.Name = tool;
        item.Input = *Json::Parse(input);
        item.Output = *Json::Parse(output);
        return item;
    }
}

// As git 2.48 writes it.
TEST(Git_ReadsStatus)
{
    auto status = ParseStatus(
        "# branch.oid 1f2e\0# branch.head main\0# branch.upstream origin/main\0# branch.ab +2 -1\0"
        "1 .M N... 100644 100644 100644 aaa bbb src/Host file.cpp\0"
        "1 A. N... 000000 100644 100644 000 bbb new.cpp\0"
        "1 MD N... 100644 100644 000000 aaa bbb gone.cpp\0"
        "2 R. N... 100644 100644 100644 aaa bbb R95 to name.cpp\0from name.cpp\0"
        "u UU N... 100644 100644 100644 100644 a b c both.cpp\0"
        "? r\xC3\xA4kna.txt\0"sv);
    CHECK_EQ(std::wstring(L"main"), status.Branch);
    CHECK_EQ(std::wstring(L"origin/main"), status.Upstream);
    CHECK(status.Ahead == 2 && status.Behind == 1 && status.Total == 6);
    auto const& f = status.Files;
    CHECK_EQ(size_t(6), f.size());
    CHECK_EQ(std::wstring(L"src/Host file.cpp"), f[0].Path);
    CHECK(f[0].Is == Change::Modified && !f[0].Staged);
    CHECK(f[1].Is == Change::New && f[1].Staged && !f[1].Untracked);
    CHECK(f[2].Is == Change::Deleted && !f[2].Staged);
    CHECK(f[3].Is == Change::Renamed && f[3].Path == L"to name.cpp" && f[3].From == L"from name.cpp");
    CHECK(f[4].Is == Change::Conflict && f[4].Path == L"both.cpp");
    CHECK(f[5].Is == Change::New && f[5].Untracked && f[5].Path == L"r\x00E4kna.txt");

    auto first = ParseStatus("# branch.oid (initial)\0# branch.head (detached)\0? a\0? b\0? c\0"sv, 2);
    CHECK(first.Commit.empty() && first.Branch.empty() && first.Files.size() == 2 && first.Total == 3);
    CHECK_EQ(0, ParseStatus("").Total);
    CHECK_EQ(0, ParseStatus("1 \0u\0?\0# branch.ab +\0"sv).Total);
}

TEST(Git_ReadsChanges)
{
    auto files = ParseChanges(
        "\n:100644 100644 aaa bbb M\0a.cpp\0:000000 100644 000 bbb A\0b.png\0:100644 000000 aaa 000 D\0c.cpp\0:100644 100644 aaa bbb R090\0old.cpp\0new.cpp\0"
        "4\t1\ta.cpp\0-\t-\tb.png\0" "0\t7\tc.cpp\0" "2\t0\t\0old.cpp\0new.cpp\0"sv);
    CHECK_EQ(size_t(4), files.size());
    CHECK(files[0].Is == Change::Modified && files[0].Added == 4 && files[0].Removed == 1);
    CHECK(files[1].Is == Change::New && files[1].Binary);
    CHECK(files[2].Is == Change::Deleted && files[2].Removed == 7);
    CHECK(files[3].Is == Change::Renamed && files[3].Path == L"new.cpp" && files[3].From == L"old.cpp" && files[3].Added == 2);

    std::vector<File> known{ { L"a.cpp" }, { L"x.cpp" } };
    Count(known, files);
    CHECK(known[0].Counted && known[0].Added == 4 && !known[1].Counted);
}

TEST(Git_ReadsLog)
{
    auto commits = ParseLog("\x1e" "abc\x1f" "1798233245\x1f" "Fix the 3 trays\n\n 12 files changed, 4 insertions(+)\n\x1e" "def\x1f" "1798233000\x1f" "Merge branch 'x'\n"sv);
    CHECK_EQ(size_t(2), commits.size());
    CHECK(commits[0].Id == L"abc" && commits[0].Title == L"Fix the 3 trays" && commits[0].Files == 12);
    CHECK_EQ(1798233245000.0, commits[0].Time);
    CHECK(commits[1].Files == 0 && commits[1].Title == L"Merge branch 'x'");
    CHECK(ParseLog("").empty());
}

TEST(Git_ReadsBranches)
{
    auto branches = ParseBranches("refs/heads/main\0aaa\0" "1798233245\0C:/Dev/Demo\0" "0 0\n"
                                  "refs/heads/agentur/fix\0bbb\0" "1798233000\0\0" "3 1\n"
                                  "refs/remotes/origin/HEAD\0aaa\0" "1798233245\0\0" "0 0\n"
                                  "refs/remotes/origin\0aaa\0" "1\0\0\n"
                                  "refs/remotes/origin/main\0aaa\0" "1798233245\0\0" "0 0\n"
                                  "refs/remotes/origin/pr/7\0ccc\0" "1798232000\0\0" "2 0\n"
                                  "refs/remotes/fork/pr/7\0ddd\0" "1798231000\0\0\n"
                                  "refs/tags/v1\0eee\0" "1\0\0\n"sv);
    CHECK_EQ(size_t(5), branches.size());
    CHECK(branches[0].Name == L"main" && !branches[0].Remote && branches[0].Worktree == L"C:/Dev/Demo" && branches[0].Ahead == 0);
    CHECK(branches[1].Name == L"agentur/fix" && branches[1].Commit == L"bbb" && branches[1].Ahead == 3 && branches[1].Behind == 1);
    CHECK_EQ(1798233000000.0, branches[1].Time);
    CHECK(branches[2].Name == L"origin/main" && branches[2].Remote);
    // Without ahead-behind, from an older git.
    CHECK(branches[4].Name == L"fork/pr/7" && branches[4].Ahead == -1 && branches[4].Behind == -1);
    CHECK_EQ(std::wstring(L"pr/7"), LocalName(branches[3]));
    CHECK(ParseBranches("").empty());

    // Not the one checked out, nor a server's that has one here already, nor
    // one on two servers twice.
    auto startable = Startable(branches);
    CHECK_EQ(size_t(2), startable.size());
    CHECK(startable[0].Name == L"agentur/fix" && startable[1].Name == L"origin/pr/7");

    // The one checked out first, and only branches here.
    branches[1].Worktree = L"C:/W/fix";
    auto choices = BranchChoices(branches, L"main", Keys()).Items();
    CHECK_EQ(size_t(2), choices.size());
    CHECK(TextOf(choices[0], L"id").empty() && TextOf(choices[0], L"text") == L"main");
    CHECK_EQ(std::wstring(L"agentur/fix"), TextOf(choices[1], L"id"));
    CHECK_EQ(std::wstring(L"agentur/fix \x00B7 ToMergeMany|3 \x00B7 WorktreeLabel"), TextOf(choices[1], L"text"));
    CHECK_EQ(std::wstring(L"GitDetached"), TextOf(BranchChoices(branches, L"", Keys()).Items().at(0), L"text"));
    // With no other, there is nothing to choose.
    CHECK(BranchChoices({ branches[0], branches[2] }, L"main", Keys()).Items().empty());
}

TEST(Git_NamesBranches)
{
    CHECK_EQ(std::wstring(L"fix-the-tray-badge"), NameFrom(L"  Fix the tray badge! "));
    CHECK_EQ(std::wstring(L"rakna-om"), NameFrom(L"R\x00E4kna \"om\""));
    CHECK_EQ(std::wstring(), NameFrom(L"../ \x4F60"));
    CHECK_EQ(std::wstring(L"nul-1"), NameFrom(L"NUL"));
    CHECK_EQ(std::wstring(L"com3-1"), NameFrom(L"com3"));
    CHECK_EQ(std::wstring(L"one-two-three-four-five-six-seven-eight"), NameFrom(L"one two three four five six seven eight nine"));
}

TEST(Git_DrawsFiles)
{
    std::vector<File> files{ { L"src/app/Host.cpp", L"", Change::Modified, false, false, true, false, 4, 1 }, { L"src/app/tests/New.cpp", L"", Change::New, true } };
    auto view = FileRows(files, 1200, L"src/app/", Keys());
    CHECK_EQ(std::wstring(L"ChangedMany|1200"), TextOf(view, L"summary"));
    CHECK_EQ(std::wstring(L"GitFirst|2"), TextOf(view, L"more"));
    CHECK(TextOf(view, L"size").empty());
    CHECK_EQ(std::wstring(L"+4 \x2212" L"1"), TextOf(FileRows(files, 2, L"src/app/", Keys()), L"size"));
    auto const& rows = view.Find(L"files")->Items();
    CHECK(TextOf(rows[0], L"name") == L"Host.cpp" && TextOf(rows[0], L"folder").empty() && TextOf(rows[0], L"size") == L"+4 \x2212" L"1");
    CHECK(TextOf(rows[1], L"folder") == L"tests" && TextOf(rows[1], L"size").empty() && Json::IsSet(rows[1], L"staged"));
    CHECK(TextOf(FileRows({}, 0, L"", Keys()), L"summary").empty());

    Status status;
    status.Ahead = 1;
    status.Behind = 3;
    CHECK_EQ(std::wstring(L"ToPushOne|1 \x00B7 ToPullMany|3"), SyncText(status, Keys()));
}

TEST(Git_DrawsDiffs)
{
    // A line that is taken out can look like a heading.
    auto blocks = DiffBlocks(L"diff --git a/x.sql b/x.sql\n--- a/x.sql\n+++ b/x.sql\n@@ -3,2 +3,2 @@ top\n--- old\n+++ new\n same\n\\ No newline at end of file\n@@ -9 +9,2 @@\n a\n+b\n", L"x.sql", Keys());
    auto const& rows = blocks.Items().at(0).Find(L"rows")->Items();
    CHECK_EQ(size_t(6), rows.size());
    CHECK_EQ(std::string("[\"-\",3,0,\"-- old\"]"), Json::ToUtf8(Json::WriteCompact(rows[0])));
    CHECK_EQ(std::string("[\"+\",0,3,\"++ new\"]"), Json::ToUtf8(Json::WriteCompact(rows[1])));
    CHECK_EQ(std::string("[\"+\",0,10,\"b\"]"), Json::ToUtf8(Json::WriteCompact(rows[5])));
    CHECK_EQ(std::wstring(L"GitNoLines"), TextOf(DiffBlocks(L"diff --git a/x b/x\nold mode 1\n", L"x", Keys()).Items().at(0), L"text"));
    // Whole: more of it, and it says so when even that is not all.
    std::wstring lines;
    for (int i = 0; i < 5000; ++i) lines += L"a\n";
    CHECK_EQ(size_t(4000), NewFileBlocks(lines, L"x", Keys()).Items().at(0).Find(L"rows")->Items().size());
    CHECK_EQ(std::wstring(L"GitCut"), TextOf(NewFileBlocks(lines, L"x", Keys()).Items().at(1), L"text"));
    CHECK_EQ(size_t(5000), NewFileBlocks(lines, L"x", Keys(), true).Items().at(0).Find(L"rows")->Items().size());
    CHECK_EQ(size_t(1), NewFileBlocks(lines, L"x", Keys(), true).Items().size());
    std::wstring all = L"@@ -1,5000 +1,5001 @@\n+new\n";
    for (int i = 0; i < 5000; ++i) all += L" a\n";
    CHECK_EQ(size_t(5001), DiffBlocks(all, L"x", Keys(), true).Items().at(0).Find(L"rows")->Items().size());
    CHECK_EQ(size_t(2), DiffBlocks(all, L"x", Keys()).Items().size());
    CHECK_EQ(std::wstring(L"512 B \x2192 1.5 KB"), TextOf(SizeBlocks(512, 1536, Keys()).Items().at(0), L"text"));

    // A file as it is, from the chat: every line unchanged, numbered from 1.
    auto plain = FileBlocks(L"one\r\ntwo\n", L"C:\\x\\a.cpp", Keys()).Items().at(0);
    auto const& unchanged = plain.Find(L"rows")->Items();
    CHECK_EQ(size_t(2), unchanged.size());
    CHECK_EQ(std::wstring(L" "), unchanged.at(1).Items().at(0).AsString().value_or(L""));
    CHECK_EQ(0, unchanged.at(1).Items().at(1).AsInt().value_or(-1));
    CHECK_EQ(2, unchanged.at(1).Items().at(2).AsInt().value_or(-1));
    CHECK_EQ(std::wstring(L"two"), unchanged.at(1).Items().at(3).AsString().value_or(L""));
    CHECK_EQ(std::wstring(L"cpp"), TextOf(plain, L"lang"));
    CHECK_EQ(size_t(1), FileBlocks(lines, L"x", Keys()).Items().size());
    std::wstring long_;
    for (size_t i = 0; i <= MostWhole; ++i) long_ += L"a\n";
    CHECK_EQ(std::wstring(L"GitCut"), TextOf(FileBlocks(long_, L"x", Keys()).Items().at(1), L"text"));
    CHECK_EQ(size_t(0), FileBlocks(L"", L"x", Keys()).Items().at(0).Find(L"rows")->Items().size());
}

TEST(Git_GathersEdits)
{
    std::vector<Chat::Item> items{
        Call(L"Write", LR"({"file_path":"C:\\X\\a.cpp","content":"1\n2\n"})", LR"({"type":"create"})"),
        Call(L"Edit", LR"({"file_path":"c:\\x\\A.cpp","old_string":"1","new_string":"3"})"),
        Call(L"Edit", LR"({"file_path":"D:\\other.txt","old_string":"1","new_string":"1\n2"})"),
        Call(L"Write", LR"({"file_path":"C:\\Users\\u\\.claude\\plans\\happy.md","content":"x"})"),
        Call(L"Read", LR"({"file_path":"C:\\X\\b.cpp"})") };
    items.push_back(items[1]);
    items.back().State = Chat::State::Denied;
    std::vector<Edited> edits;
    TakeEdits(edits, items);
    CHECK_EQ(size_t(2), edits.size());
    CHECK(edits[0].New && edits[0].Added == 3 && edits[0].Removed == 1);
    auto view = EditRows(edits, L"C:\\X", Keys());
    auto const& rows = view.Find(L"files")->Items();
    CHECK(TextOf(rows[0], L"name") == L"a.cpp" && TextOf(rows[0], L"folder").empty());
    CHECK_EQ(std::wstring(L"D:"), TextOf(rows[1], L"folder"));
    auto blocks = Value::MakeArray();
    TakeEditBlocks(blocks, items, L"C:\\X\\a.cpp");
    CHECK_EQ(size_t(2), blocks.Items().size());
}

TEST(Git_CommitNotice)
{
    Chat::Item item;
    item.Kind = Chat::Kind::Notice;
    item.Name = L"commit";
    item.Input = *Json::Parse(LR"({"title":"Fix the tray badge","files":3})");
    auto view = Chat::Describe(item, { Keys(), L"C:\\X", {} });
    CHECK_EQ(std::wstring(L"NoticeCommit|Fix the tray badge \x00B7 FilesMany|3"), TextOf(view, L"line"));
}

TEST(Git_ChoresAreCommitAndSync)
{
    CHECK(IsChore(L"commit") && IsChore(L"sync"));
    CHECK(!IsChore(L"push") && !IsChore(L""));
    CHECK(ChorePrompt(L"push", L"en-US").empty());
    // Commit does not push, and Sync does not commit.
    CHECK(ChorePrompt(L"commit", L"").find(L"Do not push") != std::wstring::npos);
    CHECK(ChorePrompt(L"sync", L"").find(L"Do not commit") != std::wstring::npos);
    CHECK(ChorePrompt(L"sync", L"sv").find(L"tag is sv") != std::wstring::npos);
    // The files the user unticked are named, and only for a commit.
    auto some = ChorePrompt(L"commit", L"", { L"src/a.cpp", L"notes.txt" });
    CHECK(some.find(L"\n- src/a.cpp") != std::wstring::npos && some.find(L"\n- notes.txt") != std::wstring::npos);
    CHECK(some.find(L"git restore --staged") != std::wstring::npos);
    CHECK(ChorePrompt(L"commit", L"").find(L"leave these files out") == std::wstring::npos);
    CHECK(ChorePrompt(L"sync", L"", { L"src/a.cpp" }).find(L"src/a.cpp") == std::wstring::npos);
    CHECK(ChoreAbout().find(L"--force") != std::wstring::npos);
}
