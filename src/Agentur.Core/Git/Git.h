#pragma once

#include <string>
#include <string_view>
#include <vector>

/// What git says about a repository, read from its own output (DESIGN.md
/// section 11). Nothing here runs git.
namespace Agentur::Core::Git
{
    enum class Change { New, Modified, Deleted, Renamed, Conflict };

    struct File
    {
        /// From the top of the repository, with "/".
        std::wstring Path;
        /// Its name before, when it has another one now.
        std::wstring From;
        Change Is{ Change::Modified };
        /// All of its change is staged.
        bool Staged{ false };
        /// Not known to git yet, so git counts no lines in it.
        bool Untracked{ false };
        /// The lines are known.
        bool Counted{ false };
        bool Binary{ false };
        int Added{ 0 }, Removed{ 0 };
        bool operator==(File const&) const = default;
    };

    struct Status
    {
        /// Empty when a commit is checked out and no branch.
        std::wstring Branch;
        /// The commit it stands on; empty before the first one.
        std::wstring Commit;
        std::wstring Upstream;
        int Ahead{ 0 }, Behind{ 0 };
        /// The first of them, and how many there are.
        std::vector<File> Files;
        int Total{ 0 };
        bool operator==(Status const&) const = default;
    };

    struct Commit
    {
        std::wstring Id, Title;
        /// Milliseconds since 1970.
        double Time{ 0 };
        /// 0 for a merge, which has none of its own.
        int Files{ 0 };
        bool Unpushed{ false };
    };

    /// `git status --porcelain=v2 --branch -z`.
    Status ParseStatus(std::string_view output, size_t most = SIZE_MAX);

    /// `git diff`, or `git show`, with `--raw --numstat -z`: the files with
    /// what became of them and their lines. Without --raw all are Modified.
    std::vector<File> ParseChanges(std::string_view output);

    /// Puts the lines in the files where they are known.
    void Count(std::vector<File>& files, std::vector<File> const& counted);

    /// `git log` with this format, and `--shortstat`.
    inline constexpr wchar_t LogFormat[] = L"--format=%x1e%H%x1f%ct%x1f%s";
    std::vector<Commit> ParseLog(std::string_view output);

    /// What a new branch and folder can be called, from what the user wrote:
    /// "Fix the tray badge!" is "fix-the-tray-badge". Empty when nothing of
    /// it can be used.
    std::wstring NameFrom(std::wstring_view text);
}
