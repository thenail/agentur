#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The parts of starting a program that need no program to test. Not named
/// Process.h: Windows' own process.h would be found here instead.
namespace Agentur::Core::Process
{
    /// One argument as CommandLineToArgvW and the C runtime read it back.
    std::wstring Quote(std::wstring_view argument);

    /// A command line for CreateProcess: the program, then its arguments.
    std::wstring CommandLine(std::wstring_view program, std::vector<std::wstring> const& arguments);

    /// The version a tool answers --version with: "2.1.337 (Claude Code)" is
    /// "2.1.337". Nothing when there is none: VS Code puts a stand-in for
    /// copilot on PATH that only says Copilot CLI is not installed.
    std::optional<std::wstring> ParseVersion(std::wstring_view output);

    /// Below, equal or above zero, part by part: 2.1.40 is after 2.1.9.
    int CompareVersions(std::wstring_view a, std::wstring_view b);

    /// The folders of a PATH, quotes off, empty ones and repeats left out.
    std::vector<std::wstring> SplitPath(std::wstring_view path);
}
