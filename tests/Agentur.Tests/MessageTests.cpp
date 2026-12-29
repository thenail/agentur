#include "Test.h"
#include "Agents/Acp/Session.h"
#include "Agents/Claude/Session.h"
#include "Agents/Message.h"
#include "Agents/Turns.h"
#include "Chat/Mentions.h"
#include "Chat/Words.h"
#include "Ui/Arrangement.h"

using namespace Agentur::Core;
using namespace Agentur::Core::Agents;
using Chat::Writing;
using Json::TextOf;

namespace
{
    Attached File(std::wstring path) { return { Chat::FileName(path), path }; }
    Attached Picture()
    {
        Attached picture{ L"a.png", L"C:\\a.png", true };
        picture.Media = L"image/png";
        picture.Data = L"QUJD";
        return picture;
    }

    template <typename T>
    struct Talking
    {
        std::vector<Json::Value> Sent;
        T Of{ [this](std::string const& line) { Sent.push_back(*Json::Parse(Json::FromUtf8(line))); return true; }, [] { return 1000.0; } };
    };
}

TEST(Message_FilesGoUnderTheWordsAndComeOffAgain)
{
    Message message(L"Look here");
    message.Files = { File(L"C:\\Dev\\a b.txt"), Picture(), File(L"\\\\server\\x\\c.cs") };
    auto text = WithFiles(message);
    CHECK_EQ(text, std::wstring(L"Look here\n\n@\"C:\\Dev\\a b.txt\"\n@\"\\\\server\\x\\c.cs\""));
    auto files = TakeFiles(text);
    CHECK_EQ(text, std::wstring(L"Look here"));
    CHECK(files == (std::vector<Attached>{ message.Files[0], message.Files[2] }));

    text = L"@\"C:\\Dev\\a.txt\"";
    CHECK_EQ(TakeFiles(text).size(), size_t{ 1 });
    CHECK(text.empty());
}

TEST(Message_WhatOnlyLooksLikeAFileStays)
{
    for (auto each : { L"Look at @src/a.cs", L"One\n@\"src/a.cs\"", L"One\n[Resource link: https://example.com/a]", L"@\"\"", L"", L"[Resource link: file:///x]" })
    {
        std::wstring text = each;
        CHECK(TakeFiles(text).empty());
        CHECK_EQ(text, std::wstring(each));
    }
}

TEST(Message_AFilesAddress)
{
    CHECK_EQ(FileUri(L"C:\\Dev\\R\x00E4kna (1) #2%.txt"), std::wstring(L"file:///C:/Dev/R%C3%A4kna%20%281%29%20%232%25.txt"));
    std::wstring text = L"Look\n[Resource link: " + FileUri(L"C:\\Dev\\R\x00E4kna (1) #2%.txt") + L"]";
    auto files = TakeFiles(text);
    CHECK_EQ(files.at(0).Path, std::wstring(L"C:\\Dev\\R\x00E4kna (1) #2%.txt"));
    CHECK_EQ(text, std::wstring(L"Look"));
}

TEST(Message_Base64AndKinds)
{
    CHECK_EQ(Base64(""), std::wstring());
    CHECK_EQ(Base64("a"), std::wstring(L"YQ=="));
    CHECK_EQ(Base64("ab"), std::wstring(L"YWI="));
    CHECK_EQ(Base64("abc\xff"), std::wstring(L"YWJj/w=="));
    CHECK_EQ(PictureKind("\x89PNG\r\n\x1a\n...."), std::wstring(L"image/png"));
    CHECK_EQ(PictureKind(std::string_view("RIFF\0\0\0\0WEBPVP8", 15)), std::wstring(L"image/webp"));
    CHECK(PictureKind("<svg/>").empty());
    Attached gone{ L"x.png", L"C:\\there is\\none.png", true };
    CHECK(!gone.Load() && !gone.Picture);
}

TEST(Message_AsItIsKept)
{
    Message message(L"Hi");
    message.Id = L"w1";
    message.Files = { File(L"C:\\a.txt"), { L"b.png", L"C:\\b.png", true } };
    CHECK(Message::FromJson(message.ToJson()) == message);
}

TEST(Message_ClaudeGetsPicturesAsPartsAndFilesAsWords)
{
    Talking<Claude::Session> claude;
    claude.Of.Start();
    Message message(L"What is it?");
    message.Files = { Picture(), File(L"C:\\a.txt") };
    claude.Of.Say(message);
    claude.Of.Receive(R"({"type":"control_response","response":{"subtype":"success","request_id":")" + Json::ToUtf8(TextOf(claude.Sent[0], L"request_id")) +
                      R"(","response":{"commands":[{"name":"compact","description":"Free up","argumentHint":"<what>"},{"name":"__own"}]}}})");
    auto said = claude.Sent.back().Find(L"message") ? claude.Sent.back() : claude.Sent[claude.Sent.size() - 1];
    auto const& parts = said.Find(L"message")->Find(L"content")->Items();
    CHECK_EQ(parts.size(), size_t{ 2 });
    CHECK_EQ(TextOf(*parts[0].Find(L"source"), L"data"), std::wstring(L"QUJD"));
    CHECK_EQ(TextOf(parts[1], L"text"), std::wstring(L"What is it?\n\n@\"C:\\a.txt\""));
    auto const& item = claude.Of.Items()[0];
    CHECK_EQ(item.Text, std::wstring(L"What is it?"));
    CHECK_EQ(item.Images.at(0), std::wstring(L"data:image/png;base64,QUJD"));
    CHECK_EQ(item.Details.Find(L"files")->Items().size(), size_t{ 1 });

    CHECK(claude.Of.Commands() == (std::vector<Chat::Command>{ { L"compact", L"Free up", L"<what>" } }));
    claude.Of.Receive(R"({"type":"system","subtype":"commands_changed","commands":[{"name":"a"},{"name":"b"}]})");
    CHECK_EQ(claude.Of.Commands().size(), size_t{ 2 });
}

TEST(Message_ReadBackFromClaudesFile)
{
    Claude::Session read([](std::string const&) { return false; });
    read.Replay(*Json::Parse(LR"({"type":"user","timestamp":"2026-12-26T07:47:09.656Z","message":{"role":"user","content":"Look\n\n@\"C:\\Dev\\a.txt\""}})"), 1);
    CHECK_EQ(read.Items().at(0).Text, std::wstring(L"Look"));
    CHECK_EQ(TextOf(read.Items()[0].Details.Find(L"files")->Items()[0], L"name"), std::wstring(L"a.txt"));
}

TEST(Message_CopilotGetsPicturesWordsAndLinks)
{
    Talking<Acp::Session> copilot;
    copilot.Of.Start();
    auto answer = [&](std::string const& result) { copilot.Of.Receive(R"({"jsonrpc":"2.0","id":)" + std::to_string(*copilot.Sent.back().Find(L"id")->AsInt()) + R"(,"result":)" + result + "}"); };
    answer(R"({"protocolVersion":1})");
    answer(R"({"sessionId":"s1"})");
    copilot.Of.Receive(R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"s1","update":{"sessionUpdate":"available_commands_update","availableCommands":[{"name":"compact","description":"Sum up","input":{"hint":"what"}},{"name":"env","description":"Show"}]}}})");
    CHECK(copilot.Of.Commands() == (std::vector<Chat::Command>{ { L"compact", L"Sum up", L"what" }, { L"env", L"Show", L"" } }));
    Message message(L"What is it?");
    message.Files = { Picture(), File(L"C:\\a.txt") };
    copilot.Of.Say(message);
    auto prompt = std::find_if(copilot.Sent.begin(), copilot.Sent.end(), [](auto const& each) { return TextOf(each, L"method") == L"session/prompt"; });
    CHECK(prompt != copilot.Sent.end());
    auto const& parts = prompt->Find(L"params")->Find(L"prompt")->Items();
    CHECK_EQ(parts.size(), size_t{ 3 });
    CHECK_EQ(TextOf(parts[0], L"mimeType"), std::wstring(L"image/png"));
    CHECK_EQ(TextOf(parts[1], L"text"), std::wstring(L"What is it?"));
    CHECK_EQ(TextOf(parts[2], L"uri"), std::wstring(L"file:///C:/a.txt"));
}

TEST(Turns_NoMoreThanTheLimitAndTheOldestFirst)
{
    std::vector<Turn> all{ { L"a", true }, { L"b", false, true, 30 }, { L"c", false, true, 10 }, { L"d" }, { L"e", false, true, 20 } };
    CHECK(Next(all, 3) == (std::vector<std::wstring>{ L"c", L"e" }));
    CHECK(Next(all, 1).empty());
    // One that went on by itself, over the limit.
    all.push_back({ L"f", true });
    CHECK(Next(all, 1).empty());
    CHECK_EQ(Next(all, 16).size(), size_t{ 3 });
}

TEST(Mentions_WhatIsBeingWritten)
{
    auto at = [](std::wstring_view text) { return Chat::WritingAt(text, text.size()); };
    CHECK(at(L"/com").Is == Writing::Kind::Command);
    CHECK_EQ(at(L"/com").Query, std::wstring(L"com"));
    CHECK(at(L"/").Is == Writing::Kind::Command);
    CHECK(at(L"/compact now").Is == Writing::Kind::Nothing);
    CHECK(at(L"see /com").Is == Writing::Kind::Nothing);
    CHECK(at(L"/usr/bin").Is == Writing::Kind::Nothing);
    CHECK(at(L"look at @src/ba").Is == Writing::Kind::File);
    CHECK_EQ(at(L"look at @src/ba").Query, std::wstring(L"src/ba"));
    CHECK(at(L"line\r@").Is == Writing::Kind::File);
    CHECK(at(L"me@example").Is == Writing::Kind::Nothing);
    CHECK(at(L"").Is == Writing::Kind::Nothing);
    // In the middle of the text, only as far as the caret.
    CHECK_EQ(Chat::WritingAt(L"@abc def", 2).Query, std::wstring(L"a"));
}

TEST(Mentions_Choosing)
{
    std::wstring text = L"see @ba please";
    auto written = Chat::Choose(text, Chat::WritingAt(text, 7), L"src/badge.py");
    CHECK_EQ(written.Text, std::wstring(L"see @src/badge.py please"));
    CHECK_EQ(written.Caret, size_t{ 18 });
    text = L"@re";
    written = Chat::Choose(text, Chat::WritingAt(text, 3), L"my docs/read me.md");
    CHECK_EQ(written.Text, std::wstring(L"@\"my docs/read me.md\" "));
    CHECK_EQ(written.Caret, written.Text.size());
    text = L"/co";
    CHECK_EQ(Chat::Choose(text, Chat::WritingAt(text, 3), L"compact").Text, std::wstring(L"/compact "));
}

TEST(Mentions_TheBestFirst)
{
    std::vector<std::wstring> files{ L"docs/badges/readme.md", L"src/PanelBadge.cpp", L"src/Badge.h", L"src/Badge.cpp", L"b/a/d.txt", L"other.txt" };
    CHECK(Chat::FindFiles(files, L"badge") == (std::vector<std::wstring>{ L"src/Badge.h", L"src/Badge.cpp", L"src/PanelBadge.cpp", L"docs/badges/readme.md" }));
    CHECK_EQ(Chat::FindFiles(files, L"src\\b", 2).at(1), std::wstring(L"src/Badge.cpp"));
    CHECK(Chat::FindFiles(files, L"bdg") == (std::vector<std::wstring>{ L"src/Badge.h", L"src/Badge.cpp", L"src/PanelBadge.cpp", L"docs/badges/readme.md" }));
    CHECK_EQ(Chat::FindFiles(files, L"", 3).size(), size_t{ 3 });
    std::vector<Chat::Command> commands{ { L"auto-compact" }, { L"compact" }, { L"context" } };
    CHECK_EQ(Chat::FindCommands(commands, L"comp").at(0).Name, std::wstring(L"compact"));
    CHECK_EQ(Chat::FindCommands(commands, L"COMP").size(), size_t{ 2 });
}

TEST(Arrangement_SideBySideThenTwoByTwo)
{
    using Ui::Arrangement;
    using Place = Arrangement::Place;
    auto one = Arrangement::Of(1, 0, 300, 300);
    CHECK(!one.Tabs && one.Places == std::vector<Place>{ { true } });
    auto two = Arrangement::Of(2, 0, 840, 500);
    CHECK(!two.Tabs && two.Columns == 2 && two.Places == (std::vector<Place>{ { true, 0, 0 }, { true, 0, 1 } }));
    CHECK_EQ(Arrangement::Of(3, 0, 1260, 500).Columns, 3);
    auto three = Arrangement::Of(3, 0, 900, 800);
    CHECK(three.Rows == 2 && three.Places[2] == (Place{ true, 1, 0, 2 }));
    auto four = Arrangement::Of(4, 0, 2000, 800);
    CHECK(four.Rows == 2 && four.Columns == 2 && four.Places[3] == (Place{ true, 1, 1 }));
}

TEST(Arrangement_TabsWithoutRoom)
{
    for (auto [chats, width, height] : { std::tuple{ 2, 839.0, 900.0 }, { 3, 900.0, 700.0 }, { 4, 2000.0, 700.0 } })
    {
        auto made = Ui::Arrangement::Of(chats, 1, width, height);
        CHECK(made.Tabs && made.Rows == 1 && made.Columns == 1);
        for (int i = 0; i < chats; ++i) CHECK_EQ(made.Places[static_cast<size_t>(i)].Shown, i == 1);
    }
}

TEST(Message_WaitingOnesGoAsOne)
{
    Message first(L"Make the lines draggable");
    first.Id = L"w1";
    first.Files.push_back({ L"a.png", L"C:\a.png" });
    Message empty;
    empty.Files.push_back({ L"b.txt", L"C:\b.txt" });
    Message third(L"And remove the label");
    auto all = Together({ first, empty, third });
    CHECK_EQ(all.Id, std::wstring(L"w1"));
    CHECK_EQ(all.Text, std::wstring(L"Make the lines draggable\n\nAnd remove the label"));
    CHECK_EQ(all.Files.size(), size_t{ 2 });
    CHECK_EQ(all.Files[1].Name, std::wstring(L"b.txt"));
    CHECK(Together({}).Empty());
    CHECK(Together({ third }) == third);
}
