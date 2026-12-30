#include "Test.h"
#include "Recording.h"
#include "Terminal/Terminal.h"
#include "Times.h"
#include "Ui/MainModel.h"

using namespace Agentur::Core;

TEST(Terminal_Ids)
{
    auto id = Terminal::IdOf(12, 3);
    CHECK_EQ(std::wstring(L"t12:3"), id);
    auto back = Terminal::FromId(id);
    CHECK(back && back->first == 12 && back->second == 3);
    CHECK(!Terminal::FromId(L"c12"));
    CHECK(!Terminal::FromId(L"t:3"));
    CHECK(!Terminal::FromId(L"t12:"));
    CHECK(!Terminal::FromId(L"t12:x"));
    CHECK(!Terminal::FromId(L"s12:dev"));
}

TEST(Terminal_KeepsWholeCharacters)
{
    CHECK_EQ(size_t(0), Terminal::Unended("abc"));
    CHECK_EQ(size_t(0), Terminal::Unended("a\xC3\xA9"));
    CHECK_EQ(size_t(1), Terminal::Unended("a\xC3"));
    CHECK_EQ(size_t(2), Terminal::Unended("a\xE2\x9E"));
    CHECK_EQ(size_t(3), Terminal::Unended("\xF0\x9F\x98"));
    CHECK_EQ(size_t(0), Terminal::Unended("\xF0\x9F\x98\x80"));

    Terminal::Kept kept;
    kept.Feed("\x1b[32mgr\xC3");
    // The half of the é waits for the rest.
    CHECK_EQ(std::wstring(L"\x1b[32mgr"), kept.From(0));
    auto sent = kept.Whole();
    kept.Feed("\xA9n\x1b[0m\r\n");
    CHECK_EQ(std::wstring(L"\x00E9n\x1b[0m\r\n"), kept.From(sent));
    CHECK_EQ(std::wstring(L"\x1b[32mgr\x00E9n\x1b[0m\r\n"), kept.From(0));
    CHECK(kept.From(kept.Whole()).empty());
}

TEST(Terminal_KeepsTheLatest)
{
    Terminal::Kept kept;
    std::string line(99, 'x');
    line += '\n';
    for (size_t i = 0; i < Terminal::MostKept / 100 + 50; ++i) kept.Feed(line);
    CHECK(kept.First() > 0);
    CHECK(kept.Whole() - kept.First() <= Terminal::MostKept);
    // From the start of a line.
    auto all = kept.From(0);
    CHECK(all.size() % 100 == 0);
    CHECK(all.front() == L'x');
    // Before what is kept is from what is kept.
    CHECK(kept.From(0) == kept.From(kept.First()));
}

TEST(Terminal_RowsFirstUnderTheirProject)
{
    double now = Time::Parse(L"2026-12-25T12:00:00Z");
    std::vector<Json::Value> conversations, terminals;
    auto conversation = Json::Value::MakeObject();
    conversation.Set(L"id", L"c1");
    conversation.Set(L"title", L"Fix it");
    conversation.Set(L"project", 1);
    conversation.Set(L"used", now - 1000);
    conversations.push_back(conversation);
    auto terminal = [&](int project, int number, bool busy, bool failed = false)
    {
        auto one = Json::Value::MakeObject();
        one.Set(L"id", Terminal::IdOf(project, number));
        one.Set(L"project", project);
        one.Set(L"name", L"Terminal " + std::to_wstring(number));
        one.Set(L"busy", busy);
        one.Set(L"failed", failed);
        terminals.push_back(one);
    };
    terminal(1, 1, true);
    terminal(1, 2, false, true);
    terminal(1, 3, false);
    // Shown though it has no conversation.
    terminal(2, 1, false);
    Ui::MainModel model;
    model.SetConversations(conversations);
    model.SetTerminals(terminals);
    model.SetProjects({ { 1, L"C:\\Dev\\One" }, { 2, L"C:\\Dev\\Two" } });
    auto rows = model.Rows(now, Recording::English().Say, L"en-US");
    std::wstring order;
    for (auto const& row : rows) order += (row.Is == Ui::Row::Kind::Terminal ? L"$" : row.Is == Ui::Row::Kind::Project ? L"#" : L"") + row.Id + L" ";
    CHECK_EQ(std::wstring(L"#1 $t1:1 $t1:2 $t1:3 c1 #2 $t2:1 "), order);
    CHECK(rows[1].Shows == Ui::Sign::Background);
    CHECK(rows[2].Shows == Ui::Sign::Failed);
    CHECK(rows[3].Shows == Ui::Sign::None);
    CHECK_EQ(std::wstring(L"Terminal 3"), rows[3].Title);
}

TEST(Terminal_ShellTellsItsCommands)
{
    // As PowerShell writes with Integration (taken from a real pwsh in a pseudo console).
    Terminal::Screen screen(10, 80);
    CHECK(!screen.Integrated());
    screen.Feed("\x1b]9;9;C:\\x5cDev\\x5cAgentur\x07\x1b]133;A\x07PS C:\\Dev\\Agentur> \x1b]133;B\x07");
    CHECK(screen.Integrated());
    CHECK(screen.Waits());
    CHECK_EQ(std::wstring(L"C:\\Dev\\Agentur"), screen.Folder());
    CHECK(screen.Runs().empty());

    // A command that fails, its output split between two pieces.
    screen.Feed("cmd /c \"echo out & exit 3\"\r\n\x1b]633;E;cmd /c \"echo out & exit 3\"\x07\x1b]133;C\x07out \r\nsec");
    CHECK(!screen.Waits());
    CHECK_EQ(size_t(1), screen.Runs().size());
    CHECK(!screen.Runs().back().Exit);
    screen.Feed("ond line\r\n\x1b]133;D;3\x07\x1b]9;9;C:\\x5cDev\x07\x1b]133;A\x07PS C:\\Dev> \x1b]133;B\x07");
    auto const& failed = screen.Runs().back();
    CHECK_EQ(1ull, failed.Number);
    CHECK_EQ(std::wstring(L"cmd /c \"echo out & exit 3\""), failed.Command);
    CHECK_EQ(std::wstring(L"C:\\Dev\\Agentur"), failed.Folder);
    CHECK(failed.Exit && *failed.Exit == 3);
    CHECK_EQ(std::wstring(L"out\nsecond line"), failed.Output);
    CHECK_EQ(std::wstring(L"C:\\Dev"), screen.Folder());
    CHECK(screen.Waits());

    // An empty line is no command; one that goes well ends with 0, and an
    // escaped ; in it is a ;.
    screen.Feed("\r\n\x1b]633;E;\x07\x1b]133;C\x07\x1b]133;D\x07\x1b]133;A\x07PS C:\\Dev> \x1b]133;B\x07");
    CHECK_EQ(size_t(1), screen.Runs().size());
    screen.Feed("echo a; echo b\r\n\x1b]633;E;echo a\\x3b echo b\x07\x1b]133;C\x07" "a\r\nb\r\n\x1b]133;D;0\x07");
    CHECK_EQ(size_t(2), screen.Runs().size());
    CHECK_EQ(std::wstring(L"echo a; echo b"), screen.Runs().back().Command);
    CHECK(screen.Runs().back().Exit == 0);
    CHECK_EQ(std::wstring(L"a\nb"), screen.Runs().back().Output);
    // Nothing of it is shown.
    CHECK(screen.Text(100).find(L"133") == std::wstring::npos);
}

TEST(Terminal_ScreenIsTheTextShown)
{
    Terminal::Screen screen(5, 40);
    CHECK(screen.Text(10).empty());
    // Colours are left out, and a line is drawn again over itself.
    screen.Feed("\x1b[32mok\x1b[0m-42\r\n");
    screen.Feed("PS C:\\Dev> npm run dev\r\nloading\rready  \r\n");
    CHECK_EQ(std::wstring(L"ok-42\nPS C:\\Dev> npm run dev\nready\n"), screen.Text(10));
    CHECK_EQ(std::wstring(L"ready\n"), screen.Text(1));

    // The console moves the cursor and erases, and gives its title in OSC.
    Terminal::Screen moved(5, 20);
    moved.Feed("\x1b]0;title\x07" "abcdef\x1b[3D" "X\x1b[K\r\n\x1b[1;1Hz\x1b[3;2Hy");
    CHECK_EQ(std::wstring(L"zbcX\n\n y\n"), moved.Text(10));
    moved.Feed("\x1b[2J\x1b[H" "clean");
    CHECK_EQ(std::wstring(L"clean\n"), moved.Text(3));

    // What goes up out of the screen is kept, and long lines wrap.
    Terminal::Screen small(2, 4);
    small.Feed("one\r\ntwo\r\nthree\r\n");
    CHECK_EQ(std::wstring(L"one\ntwo\nthre\ne\n"), small.Text(10));

    // A character cut between two pieces is whole.
    Terminal::Screen cut(2, 10);
    auto changes = cut.Changes();
    cut.Feed("caf\xC3");
    cut.Feed("\xA9");
    CHECK_EQ(std::wstring(L"caf\u00e9\n"), cut.Text(1));
    CHECK(cut.Changes() != changes);
}

TEST(Terminal_BoxTellsCommandsFromWords)
{
    using Terminal::LooksLikeCommand;
    for (auto command : { L"git status", L"npm run dev", L"Get-ChildItem -Recurse", L"./build.ps1", L".\\build.ps1", L"$env:PATH",
                          L"node server.js", L"cd src", L"ls", L"!start the server", L"dotnet test --no-build", L"C:\\Tools\\x.exe" })
        CHECK(LooksLikeCommand(command));
    for (auto words : { L"why did the build fail?", L"start the server", L"git is broken", L"make it faster", L"fix the tests please",
                        L"what does this error mean", L"run the tests", L"", L"!", L"npm run dev\nand then open it" })
        CHECK(!LooksLikeCommand(words));
}
