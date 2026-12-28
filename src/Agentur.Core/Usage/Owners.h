#pragma once

#include <string>
#include <utility>
#include <vector>

/// Which project a program runs for when Agentur did not start it (DESIGN.md
/// section 8, "Resource use").
namespace Agentur::Core::Usage
{
    struct Runs
    {
        unsigned long Id{ 0 }, Parent{ 0 };
        long long Began{ 0 };
        /// Where it works, and its own file; empty when Windows does not say.
        std::wstring Folder, Path;
    };

    /// A project's number and a folder of it.
    using Folders = std::vector<std::pair<long long, std::wstring>>;

    /// Adds those of a project: its own, and those with its name below data,
    /// where programs keep what they need (AppData\Local and the like).
    void AddFolders(Folders& folders, long long project, std::wstring const& folder, std::vector<std::wstring> const& data);

    /// For each of them the project, or 0: the one it works in, or else its
    /// file is in, or else that of what started it. "One-copy" beside "One" is
    /// taken for a part of it, when it is no project itself.
    std::vector<long long> Owners(std::vector<Runs> const& programs, Folders const& folders);
}
