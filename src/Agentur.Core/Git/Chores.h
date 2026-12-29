#pragma once

#include <string>
#include <string_view>
#include <vector>

/// The git work that the Changes view's buttons ask an agent for (DESIGN.md
/// section 11): what it is told. What it says is shown below the buttons
/// and kept nowhere.
namespace Agentur::Core::Git
{
    /// Commit and Sync; anything else is none.
    bool IsChore(std::wstring_view what);
    /// Where it runs, and what it must never do: for its system prompt.
    std::wstring ChoreAbout();
    /// What it is asked to do. language: the tag of the one to answer in.
    /// leave: files a commit is not to have, as git names them.
    std::wstring ChorePrompt(std::wstring_view what, std::wstring_view language, std::vector<std::wstring> const& leave = {});
}
