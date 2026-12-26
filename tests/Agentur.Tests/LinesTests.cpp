#include "Test.h"
#include "Lines.h"

using Agentur::Core::LineSplitter;

namespace
{
    struct Collected
    {
        std::vector<std::string> Lines;
        std::function<void(std::string_view)> Into = [this](std::string_view line) { Lines.emplace_back(line); };
    };
}

TEST(Lines_CutAnywhereComeOutWhole)
{
    // Every way of cutting the text in two, through the UTF-8 of an å too.
    std::string const text = "{\"a\":1}\n{\"b\":\"\xC3\xA5\"}\r\n\n{\"c\":3}\n";
    for (size_t cut = 0; cut <= text.size(); ++cut)
    {
        LineSplitter splitter;
        Collected got;
        splitter.Feed(std::string_view(text).substr(0, cut), got.Into);
        splitter.Feed(std::string_view(text).substr(cut), got.Into);
        CHECK_EQ(size_t(3), got.Lines.size());
        CHECK_EQ(std::string("{\"a\":1}"), got.Lines[0]);
        CHECK_EQ(std::string("{\"b\":\"\xC3\xA5\"}"), got.Lines[1]);
        CHECK_EQ(std::string("{\"c\":3}"), got.Lines[2]);
    }
}

TEST(Lines_LastOneWithoutAnEndingComesAtFinish)
{
    LineSplitter splitter;
    Collected got;
    splitter.Feed("one\ntwo", got.Into);
    CHECK_EQ(size_t(1), got.Lines.size());
    splitter.Finish(got.Into);
    CHECK_EQ(size_t(2), got.Lines.size());
    splitter.Finish(got.Into);
    CHECK_EQ(size_t(2), got.Lines.size());
}

TEST(Lines_TooLongIsDroppedAndTheNextIsRead)
{
    LineSplitter splitter(10);
    Collected got;
    for (int i = 0; i < 5; ++i) splitter.Feed("12345", got.Into);
    splitter.Feed("\nshort\n12345678901\nend\n", got.Into);
    CHECK_EQ(2, splitter.Dropped());
    CHECK_EQ(size_t(2), got.Lines.size());
    CHECK_EQ(std::string("short"), got.Lines[0]);
    CHECK_EQ(std::string("end"), got.Lines[1]);
}

TEST(Lines_EndIsTrimmed)
{
    for (auto [text, left] : std::initializer_list<std::pair<std::wstring, std::wstring>>{
        { L"", L"" }, { L" \r\n\t", L"" }, { L"Hi", L"Hi" }, { L" Hi there \n\n", L" Hi there" } })
    {
        Agentur::Core::TrimEnd(text);
        CHECK(text == left);
    }
}
