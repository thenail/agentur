#include "pch.h"
#include "Git/Chores.h"

namespace Agentur::Core::Git
{
    bool IsChore(std::wstring_view what) { return what == L"commit" || what == L"sync"; }

    std::wstring ChoreAbout()
    {
        return L"You were started by Agentur, from the Changes view of this project, to do one piece of Git work. "
               L"Nobody can answer you while you work, and nothing of this session is kept. "
               L"You may run git and read files; everything else is refused, so do not try to edit files or run other programs. "
               L"Never use --force, --no-verify or anything else that rewrites commits that are already pushed, and never discard or reset the user's changes. "
               L"When you are done, say in one or two short sentences what you did, or why you stopped, for the user to read.";
    }

    std::wstring ChorePrompt(std::wstring_view what, std::wstring_view language, std::vector<std::wstring> const& leave)
    {
        std::wstring prompt;
        if (what == L"commit")
        {
            prompt = L"Commit all the changes that are not committed in this repository. "
                     L"Look at them first (git status, git diff) and at the latest commits (git log), and write the message in the style of those, "
                     L"following any rules this project has for commit messages. "
                     L"If the changes are clearly about unrelated things, make one commit for each. "
                     L"Leave out files that look like secrets, such as .env files and keys, and say so if there are any. Do not push.";
            if (!leave.empty())
            {
                prompt += L"\n\nThe user chose to leave these files out, paths as git status names them: do not stage or commit them, "
                          L"and if one is staged already, unstage it with git restore --staged, which keeps its changes in the working tree as they are. "
                          L"Commit the rest as above.\n";
                for (auto const& path : leave) prompt += L"\n- " + path;
            }
        }
        else if (what == L"sync")
            prompt = L"Bring the current branch up to date with its remote, and push its commits. "
                     L"Fetch first. If the remote has commits that the branch lacks, pull them as this repository is configured to; "
                     L"if git asks how to reconcile divergent branches, rebase, and use --autostash when there are changes that are not committed. "
                     L"If there is a conflict, abort the rebase or merge so that everything is as it was, name the files in conflict, and stop. "
                     L"Then push. If the branch has no upstream, push it to origin under the same name and set that as its upstream. "
                     L"If there is no remote, say so and stop. Do not commit anything.";
        else return {};
        if (!language.empty()) prompt += L"\n\nWrite what you say to the user in the language whose tag is " + std::wstring(language) + L".";
        return prompt;
    }
}
