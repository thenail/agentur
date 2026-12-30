#pragma once

#include <string>
#include <vector>
#include "Store/Store.h"

/// Working copies of a project, one for a conversation (DESIGN.md section
/// 11): the only thing that Agentur itself does with git, and only when the
/// user has chosen it. All of this runs git, so not on the main thread.
///
/// Only what is in Agentur's own folder for them, and in the store, is ever
/// removed.
namespace Agentur::Worktrees
{
    using Record = Core::Store::WorktreeRecord;

    /// %USERPROFILE%\.agentur\worktrees.
    std::wstring Root();

    /// Whether a folder is a copy, or in one.
    bool Holds(Record const& copy, std::wstring const& folder);

    struct Made
    {
        /// Empty when it went well; otherwise "noCommit" or "failed".
        std::wstring Problem;
        Record Copy;
        /// Where the agent works: the project may be a part of a repository.
        std::wstring Folder;
    };
    /// On a new branch from the commit that is checked out now; or, given
    /// one, on a branch that is there and checked out nowhere. One on a
    /// server ("origin/fix", remote) gets a branch here, "fix", that follows it.
    /// name: of the folder, and of the new branch.
    Made Make(std::wstring const& project, std::wstring const& name, std::wstring const& branch = {}, bool remote = false);

    struct State
    {
        bool Ok{ false };
        /// Not committed: the first of them, and how many there are.
        std::vector<std::wstring> Files;
        int FileCount{ 0 };
        /// The titles of commits that are on no other branch.
        std::vector<std::wstring> Commits;
        /// To see whether anything has changed since the user was asked.
        std::wstring Seen;
    };
    State Look(Record const& copy);

    /// "changed" when it is not as the user was told, "open" when a program
    /// has something in it open, "failed", or empty when it is gone.
    std::wstring Remove(Record const& copy, bool branch, std::wstring const& seen);

    /// Takes one away that nothing at all has happened in, with its branch.
    bool Forsake(Record const& copy);
}
