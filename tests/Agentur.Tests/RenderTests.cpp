#include "Test.h"
#include "Render/Diff.h"
#include "Render/Markdown.h"

using namespace Agentur::Core::Render;

namespace
{
    std::wstring Shape(std::vector<DiffRow> const& rows)
    {
        std::wstring shape;
        for (auto const& row : rows) shape += row.Kind + row.Text + L"|";
        return shape;
    }
}

TEST(Diff_KeepsWhatIsAlike)
{
    auto rows = Diff(L"a\nb\nc\nd\n", L"a\nx\nc\ny\nd\n");
    CHECK_EQ(std::wstring(L" a|-b|+x| c|+y| d|"), Shape(rows));
    CHECK_EQ(2, Added(rows));
    CHECK_EQ(1, Removed(rows));
    CHECK_EQ(4, rows.back().Old);
    CHECK_EQ(5, rows.back().New);
}

TEST(Diff_NewFileAndNothing)
{
    CHECK_EQ(std::wstring(L"+a|+b|"), Shape(Diff(L"", L"a\r\nb")));
    CHECK(Diff(L"", L"").empty());
    CHECK_EQ(std::wstring(L" a|"), Shape(Diff(L"a", L"a")));
}

TEST(Diff_LargeChangesAreStillWhole)
{
    std::wstring a, b;
    for (int i = 0; i < 3000; ++i) a += L"a" + std::to_wstring(i) + L"\n", b += L"b" + std::to_wstring(i) + L"\n";
    auto rows = Diff(a, b);
    CHECK_EQ(3000, Added(rows));
    CHECK_EQ(3000, Removed(rows));
}

TEST(Markdown_Github)
{
    CHECK_EQ(std::wstring(L"<h2>A</h2><ul><li>b <strong>c</strong></li></ul>"), MarkdownToHtml(L"## A\n- b **c**"));
    CHECK_EQ(std::wstring(L"<div class=\"table\"><table><thead><tr><th>a</th><th class=\"right\">b</th></tr></thead>"
                          L"<tbody><tr><td>1</td><td class=\"right\">2</td></tr></tbody></table></div>"),
             MarkdownToHtml(L"|a|b|\n|-|-:|\n|1|2|"));
    CHECK_EQ(std::wstring(L"<pre><code data-lang=\"cpp\">a &lt; b\n</code></pre>"), MarkdownToHtml(L"```cpp\na < b\n```"));
}

TEST(Markdown_HtmlIsNeverHtml)
{
    for (auto text : { L"<script>alert(1)</script>", L"a <img src=x onerror=alert(1)> b", L"<b>x</b>" })
    {
        auto html = MarkdownToHtml(text);
        CHECK(html.find(L"<script") == std::wstring::npos && html.find(L"<img") == std::wstring::npos && html.find(L"<b>") == std::wstring::npos);
        CHECK(html.find(L"&lt;") != std::wstring::npos);
    }
}

TEST(Markdown_OnlySafeLinks)
{
    CHECK_EQ(std::wstring(L"<p><a href=\"https://a.b/?x=1&amp;y=2\">t</a></p>"), MarkdownToHtml(L"[t](https://a.b/?x=1&y=2)"));
    CHECK_EQ(std::wstring(L"<p><a data-file=\"src/a.cpp:12\">t</a></p>"), MarkdownToHtml(L"[t](src/a.cpp:12)"));
    for (auto text : { L"[t](javascript:alert(1))", L"[t](JaVaScript&#58;alert(1))", L"[t](data:text/html,x)", L"![t](file:///c:/x)", L"[t](\"onclick=x)" })
        CHECK(MarkdownToHtml(text).find(L"href") == std::wstring::npos);
    // A picture by address is a link, so nothing is fetched.
    CHECK_EQ(std::wstring(L"<p><a href=\"https://a.b/c.png\">t</a></p>"), MarkdownToHtml(L"![t](https://a.b/c.png)"));
}

TEST(Markdown_HalfWrittenWhileStreaming)
{
    // Every beginning of an answer is drawn as it arrives.
    std::wstring text = L"# A\n\n| a | b |\n|---|---|\n| `x` | **y** |\n\n```cpp\nint a;\n```\n[l](https://a.b)";
    for (size_t i = 0; i <= text.size(); ++i) MarkdownToHtml(std::wstring_view(text).substr(0, i));
}
