#include "Test.h"
#include "Programs.h"

#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

using namespace Agentur::Core::Process;

TEST(Process_ArgumentsAreReadBackAsTheyWere)
{
    std::vector<std::wstring> const arguments{ L"plain", L"", L"two words", L"say \"hi\"", L"C:\\path\\", L"C:\\a b\\",
                                               L"\\\"", L"a\\\\\"b", L"tab\there", L"& del *", L"%PATH%", L"\u00E5\u00E4\u00F6" };
    int count = 0;
    auto line = CommandLine(L"C:\\Program Files\\x.exe", arguments);
    auto read = CommandLineToArgvW(line.c_str(), &count);
    CHECK_EQ(static_cast<int>(arguments.size()) + 1, count);
    CHECK_EQ(std::wstring(L"C:\\Program Files\\x.exe"), std::wstring(read[0]));
    for (size_t i = 0; i < arguments.size(); ++i) CHECK_EQ(arguments[i], std::wstring(read[i + 1]));
    LocalFree(read);
}

TEST(Process_VersionIsFoundInWhatAToolSays)
{
    CHECK_EQ(std::wstring(L"2.1.337"), *ParseVersion(L"2.1.337 (Claude Code)\r\n"));
    CHECK_EQ(std::wstring(L"1.0.12"), *ParseVersion(L"GitHub Copilot CLI v1.0.12."));
}

TEST(Process_StandInWithoutAVersionIsNotTheTool)
{
    // What VS Code's copilot stand-in answers --version with.
    CHECK(!ParseVersion(L"GitHub Copilot CLI was not found. Run copilot in a terminal to install it, or see "
                        L"https://docs.github.com/en/copilot"));
    CHECK(!ParseVersion(L""));
    CHECK(!ParseVersion(L"since 2026, 1.5 times"));
}

TEST(Process_VersionsCompareByNumber)
{
    CHECK(CompareVersions(L"2.1.40", L"2.1.9") > 0);
    CHECK(CompareVersions(L"2.1", L"2.1.0") == 0);
    CHECK(CompareVersions(L"1.99.99", L"2.0.0") < 0);
}

TEST(Process_PathIsSplitCleanly)
{
    auto folders = SplitPath(L"C:\\a;;\"C:\\b c\\\";c:\\A\\;C:\\");
    CHECK_EQ(size_t(3), folders.size());
    CHECK_EQ(std::wstring(L"C:\\a"), folders[0]);
    CHECK_EQ(std::wstring(L"C:\\b c"), folders[1]);
    CHECK_EQ(std::wstring(L"C:\\"), folders[2]);
}
