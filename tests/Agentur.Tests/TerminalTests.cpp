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

TEST(Terminal_BoxKnowsTheShellsOwnNames)
{
    using Terminal::LooksLikeCommand;
    auto known = [](std::wstring const& name) { return name == L"deploy" || name == L"find" || name == L"get-date" || name == L"sort"; };
    for (auto command : { L"deploy staging", L"deploy", L"get-date", L"find /i \"x\" a.txt", L"sort -Unique", L"go build", L"make clean", L"code .", L"start notepad",
                          L"copy a.txt b.txt", L"if (1) { 2 }", L"clear", L"cd ..", L"foreach ($i in 1..2) { $i }", L"npm test | clip" })
        CHECK(LooksLikeCommand(command, known));
    for (auto words : { L"find files that are big", L"sort the list by name", L"go through the code", L"code review this", L"copy the button from settings", L"if it fails, tell me",
                        L"deploy is broken", L"re-run the tests", L"yes", L"continue", L"stop", L"unknown thing", L"make it faster" })
        CHECK(!LooksLikeCommand(words, known));
}

TEST(Terminal_CommandPromptsOwnAreCommands)
{
    using Terminal::LooksLikeCommand;
    for (auto command : { L"ver", L"VER", L"vol c:", L"dir /s /b *.txt", L"dir/w", L"rd /s /q out", L"del /q a.txt", L"copy old new", L"move x y", L"rename a.txt b.txt", L"set", L"set PORT=3000",
                          L"set path", L"time", L"date /t", L"path", L"tree", L"xcopy src dst /e", L"systeminfo", L"whoami", L"echo %PATH%", L"find \"two words here\" a.txt", L"type notes" })
        CHECK(LooksLikeCommand(command));
    for (auto words : { L"copy all files", L"move everything up", L"rename this file", L"time the build for me", L"set the port to 3000", L"date is wrong", L"call the api twice" })
        CHECK(!LooksLikeCommand(words));

    for (auto command : { L"dir", L"dir /s", L"ipconfig /all", L"copy old new", L"ver" }) CHECK(Terminal::RunsAnywhere(command));
    for (auto other : { L"cd src", L"cls", L"set A=b", L"exit", L"npm run dev", L"copy all files", L"y", L"stop the server" }) CHECK(!Terminal::RunsAnywhere(other));
}

TEST(Terminal_CommandPromptsOwnInPowerShell)
{
    auto is = [](wchar_t const* written, wchar_t const* runs) { CHECK_EQ(std::wstring(runs), Terminal::ForPowerShell(written)); };
    is(L"dir /s /b *.txt", L"cmd /c 'dir /s /b *.txt'");
    is(L"dir/w", L"cmd /c 'dir/w'");
    is(L"ver", L"cmd /c ver");
    is(L"time", L"cmd /c time /t");
    is(L"echo %PATH%", L"cmd /c 'echo %PATH%'");
    is(L"type \"it's.txt\" | find \"x\"", L"type \"it's.txt\" | find \"x\"");
    is(L"find \"it's\" a.txt", L"cmd /c 'find \"it''s\" a.txt'");
    is(L"dir /b | findstr txt", L"cmd /c 'dir /b | findstr txt'");
    is(L"cd /d D:\\My Files", L"cd 'D:\\My Files'");
    is(L"cd /d \"D:\\My Files\"", L"cd 'D:\\My Files'");
    is(L"cd %TEMP%", L"cd ([Environment]::ExpandEnvironmentVariables('%TEMP%'))");
    is(L"set", L"cmd /c set");
    is(L"set PORT=3000", L"$env:PORT = '3000'");
    is(L"set PATH=%PATH%;C:\\x", L"$env:PATH = ([Environment]::ExpandEnvironmentVariables('%PATH%;C:\\x'))");
    is(L"set /a 1+2", L"cmd /c 'set /a 1+2'");
    is(L"set \"A=b c\"", L"$env:A = 'b c'");
    // PowerShell's own, and what it knows as well, are as they were.
    for (auto same : { L"dir", L"dir src", L"dir -Recurse", L"dir /b | select -First 3", L"cd src", L"cd ..", L"copy a b", L"echo hi", L"echo a /b", L"ls /usr/bin", L"dir /usr/bin", L"set x 5",
                       L"git status", L"del $file /q", L"npm run dev", L"ipconfig /all", L"cls" })
        is(same, same);
}

TEST(Terminal_WhatIsSaidStandsInIt)
{
    CHECK_EQ(std::wstring(L"\x1b[95m\u203a\x1b[0m \x1b[90mstop server\x1b[0m\r\n"), Terminal::Spoken(L"stop server\n", true));
    CHECK_EQ(std::wstring(L"\x1b[95m\u2022\x1b[0m Stopped port 3000.\r\n  Start it again?\r\n"), Terminal::Spoken(L"**Stopped** port `3000`.\n\nStart it again?", false));
    CHECK(Terminal::Spoken(L" \n", false).empty());
    // Nothing that was said moves the cursor or sets a title.
    CHECK_EQ(std::wstring(L"\x1b[95m\u2022\x1b[0m a[2Jb]0;c\r\n"), Terminal::Spoken(L"a\x1b[2Jb\x1b]0;c\x07\x9b", false));
    CHECK(Terminal::Spoken(std::wstring(9000, L'a'), true).size() < 450);
    Terminal::Screen screen(5, 40);
    screen.Feed("\x1b[?1049h");
    CHECK(screen.Alternate());
    screen.Feed("\x1b[?1049l");
    CHECK(!screen.Alternate());
}

TEST(Terminal_HistoryAndWhatItSuggests)
{
    auto history = Terminal::HistoryOf(L"git status\r\nnpm test\nforeach ($i in 1..2) {`\n  $i`\n}\ngit status\nGit push\n\n");
    CHECK_EQ(size_t(4), history.size());
    CHECK_EQ(std::wstring(L"npm test"), history[0]);
    CHECK_EQ(std::wstring(L"foreach ($i in 1..2) {\n  $i\n}"), history[1]);
    CHECK_EQ(std::wstring(L"git status"), history[2]);
    CHECK_EQ(size_t(2), Terminal::HistoryOf(L"a\nb\nc\n", 2).size());

    CHECK_EQ(std::wstring(L"Git push"), Terminal::Suggestion(history, L"git "));
    CHECK_EQ(std::wstring(L"git status"), Terminal::Suggestion(history, L"git s"));
    CHECK(Terminal::Suggestion(history, L"git status").empty());
    CHECK(Terminal::Suggestion(history, L"").empty());
}

TEST(Terminal_ShellAnswersTab)
{
    Terminal::Screen screen(5, 40);
    screen.Feed("\x1b]133;A\x07PS> \x1b]133;B\x07");
    CHECK(screen.Waits());
    CHECK_EQ(0ull, screen.Answers());
    screen.Feed("\x1b]633;AgenturDone\x07");
    CHECK_EQ(1ull, screen.Answers());
    CHECK(screen.Waits());
    CHECK_EQ(std::wstring(L"PS>\n"), screen.Text(5));
}

TEST(Terminal_CtrlCIsNoFailure)
{
    CHECK(!Terminal::WentWrong(0));
    // As the shell writes STATUS_CONTROL_C_EXIT.
    CHECK(!Terminal::WentWrong(-1073741510));
    CHECK(!Terminal::WentWrong(130));
    CHECK(Terminal::WentWrong(1));
    CHECK(Terminal::WentWrong(-1073741819));
}
