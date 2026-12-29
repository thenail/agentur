#include "Test.h"
#include "Recording.h"
#include "Chat/Words.h"
#include "Chat/Progress.h"

using namespace Agentur::Core::Chat;

TEST(Words_NamesBecomeWords)
{
    for (auto [name, words] : { std::pair{ L"file_path", L"File path" }, std::pair{ L"oldString", L"Old string" },
                                std::pair{ L"mcp__blender__get_objects_summary", L"Blender \x00B7 Get objects summary" },
                                std::pair{ L"mcp__claude-in-chrome__tabs_context_mcp", L"Claude in chrome \x00B7 Tabs context mcp" },
                                std::pair{ L"NotebookEdit", L"Notebook edit" }, std::pair{ L"URL", L"URL" }, std::pair{ L"-n", L"N" },
                                std::pair{ L"MCPTool", L"MCP tool" }, std::pair{ L"", L"" } })
        CHECK_EQ(std::wstring(words), Humanize(name));
}

TEST(Words_NotesAreLeftOut)
{
    CHECK_EQ(std::wstring(L"4"), WithoutNotes(L"  <tools-used-before-summary>Bash</tools-used-before-summary>\n4"));
    CHECK_EQ(std::wstring(L"text"), WithoutNotes(L"text\n<system-reminder>\nsecret\n</system-reminder>"));
    CHECK_EQ(std::wstring(L"File not found"), WithoutNotes(L"<tool_use_error>File not found</tool_use_error>"));
    // What people write is left alone.
    for (auto text : { L"use <div> and </div>", L"a < b_c > d", L"<my-element> alone", L"" })
        CHECK_EQ(std::wstring(text), WithoutNotes(text));
}

TEST(Words_Paths)
{
    CHECK_EQ(std::wstring(L"src\\a.cpp"), ShortPath(L"C:\\Dev\\X\\src\\a.cpp", L"c:\\dev\\x"));
    CHECK_EQ(std::wstring(L"C:\\Dev\\Xyz\\a"), ShortPath(L"C:\\Dev\\Xyz\\a", L"C:\\Dev\\X"));
    CHECK_EQ(std::wstring(L"a.cpp"), FileName(L"C:/Dev/a.cpp"));
}

TEST(Words_HiddenCharactersAreShown)
{
    CHECK_EQ(std::wstring(L"rm[U+202E]x[U+0007]\ny"), Visible(L"rm\x202Ex\x0007\ny"));
}

TEST(Words_DataAfterWordsIsWrittenOutToo)
{
    auto say = Recording::English().Say;
    auto out = Agentur::Core::Json::WriteCompact(WriteOut(Agentur::Core::Json::Value(LR"(API Error: 400 {"type":"error","error":{"message":"Too long"}})"), say));
    CHECK(out.find(LR"("text":"API Error: 400")") != std::wstring::npos);
    CHECK(out.find(L"Too long") != std::wstring::npos && out.find(L"\\\"") == std::wstring::npos);
    // Not where all of it must be seen as it is, and not what only ends so.
    CHECK(Agentur::Core::Json::WriteCompact(WriteOut(Agentur::Core::Json::Value(L"a {\"b\":1}"), say, true)).find(L"\\\"b\\\"") != std::wstring::npos);
    CHECK_EQ(std::wstring(LR"([{"t":"text","text":"if (a) { b }"}])"), Agentur::Core::Json::WriteCompact(WriteOut(Agentur::Core::Json::Value(L"if (a) { b }"), say)));
}

TEST(Words_WhatTheUserWroteThemselves)
{
    using Agentur::Core::Chat::OwnWords;
    std::wstring put = L"Fix what was flagged.\n1. This\n2. That\n";
    CHECK_EQ(OwnWords(put, put), std::wstring());
    // As the box gives it back.
    CHECK_EQ(OwnWords(L"Fix what was flagged.\r1. This\r2. That\r", put), std::wstring());
    CHECK_EQ(OwnWords(L"Mine\rtoo\r\rFix what was flagged.\r1. This\r2. That", put), std::wstring(L"Mine\ntoo"));
    // Changed, or more said: all of it is the user's now.
    for (std::wstring text : { L"Fix what was flagged.\r1. This", L"Fix what was flagged.\r1. This\r2. That\r3. And more", L"Please Fix what was flagged.\r1. This\r2. That", L"Something else\r", L"" })
        CHECK_EQ(OwnWords(text, put), text);
    CHECK_EQ(OwnWords(L"Mine", L""), std::wstring(L"Mine"));
}

TEST(Words_TokensRounded)
{
    // The decimal sign is the PC's.
    auto round = [](double number)
    {
        auto text = Agentur::Core::Chat::Rounded(number);
        for (auto& c : text) if (c == L',') c = L'.';
        return text;
    };
    CHECK_EQ(round(999), std::wstring(L"999"));
    CHECK_EQ(round(1000), std::wstring(L"1k"));
    CHECK_EQ(round(51'852), std::wstring(L"51.9k"));
    CHECK_EQ(round(99'960), std::wstring(L"100k"));
    CHECK_EQ(round(355'685), std::wstring(L"356k"));
    CHECK_EQ(round(999'600), std::wstring(L"1M"));
    CHECK_EQ(round(3'469'510), std::wstring(L"3.5M"));
    CHECK_EQ(round(355'685'040), std::wstring(L"356M"));
}

TEST(Words_TokensPerSecond)
{
    Speed speed;
    CHECK_EQ(0.0, speed.PerSecond(10));
    speed.Take(10, 0);
    // Not before a second has passed.
    CHECK_EQ(0.0, speed.PerSecond(10.5));
    speed.Take(11, 40);
    speed.Take(12, 80);
    CHECK_NEAR(40.0, speed.PerSecond(12), 0.001);
    // The next reply begins at 0 again; what was written before counts.
    speed.Take(13, 20);
    CHECK_NEAR(100.0 / 3, speed.PerSecond(13), 0.001);
    // Over the last five seconds only.
    CHECK_NEAR(12.0, speed.PerSecond(16), 0.001);
    // Nothing came for that long.
    CHECK_EQ(0.0, speed.PerSecond(19));
    speed.Take(20, 20);
    CHECK_EQ(0.0, speed.PerSecond(20));
    speed.Take(22, 70);
    CHECK_NEAR(10.0, speed.PerSecond(22), 0.001);
    speed.Clear();
    CHECK_EQ(0.0, speed.PerSecond(22));
}

TEST(Words_TokensPace)
{
    Pace trace;
    CHECK_EQ(0.0, trace.Highest());
    CHECK_EQ(0.0, trace.Average());
    trace.Add(100, 10);
    // The same second again takes the place of what it said.
    trace.Add(100, 30);
    // The seconds that nothing was told of wrote nothing.
    trace.Add(103, 50);
    CHECK_EQ(size_t{ 4 }, trace.Values().size());
    CHECK_EQ(30.0, trace.Values()[0]);
    CHECK_EQ(0.0, trace.Values()[1]);
    CHECK_EQ(50.0, trace.Values()[3]);
    CHECK_EQ(103LL, trace.Last());
    CHECK_EQ(50.0, trace.Highest());
    CHECK_NEAR(20.0, trace.Average(), 0.001);
    // A minute only, also after a long time without.
    trace.Add(10000, 5);
    CHECK_EQ(Pace::Length, trace.Values().size());
    CHECK_EQ(5.0, trace.Highest());
    for (long long second = 10001; second < 10100; ++second) trace.Add(second, 1);
    CHECK_EQ(Pace::Length, trace.Values().size());
    CHECK_EQ(1.0, trace.Values().front());
    trace.Clear();
    CHECK(trace.Values().empty());

    CHECK_EQ(10.0, Pace::Top(0));
    CHECK_EQ(10.0, Pace::Top(10));
    CHECK_EQ(20.0, Pace::Top(11));
    CHECK_EQ(50.0, Pace::Top(42));
    CHECK_EQ(100.0, Pace::Top(51));
    CHECK_EQ(200.0, Pace::Top(180));
    CHECK_EQ(1000.0, Pace::Top(501));
}
