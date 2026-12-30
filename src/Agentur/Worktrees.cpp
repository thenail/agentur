#include "pch.h"
#include "Worktrees.h"
#include <algorithm>
#include <cwctype>
#include <shlobj.h>
#include "Chat/Words.h"
#include "Git/Git.h"
#include "Json.h"
#include "Settings.h"
#include "Trace.h"
#include "Native/Git.h"

namespace Agentur::Worktrees
{
    namespace Git = Native::Git;

    namespace
    {
        constexpr DWORD Long = 10 * 60 * 1000;
        constexpr int MostListed = 8, MostCommits = 20;

        std::wstring Lower(std::wstring text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return c == L'/' ? L'\\' : static_cast<wchar_t>(towlower(c)); });
            return text;
        }

        bool IsThere(std::wstring const& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

        bool Ours(Record const& copy)
        {
            return !copy.Branch.empty() && copy.Folder.find(L"..") == std::wstring::npos && Lower(copy.Folder).starts_with(Lower(Root()) + L"\\");
        }

        std::vector<std::wstring> LinesOf(std::string const& text)
        {
            std::vector<std::wstring> lines;
            auto all = Core::Json::FromUtf8(text);
            for (size_t at = 0; at < all.size();)
            {
                auto end = (std::min)(all.find(L'\n', at), all.size());
                lines.push_back(all.substr(at, end - at));
                at = end + 1;
            }
            return lines;
        }

        void Failed(wchar_t const* what, Git::Output const& told)
        {
            Trace::Log(std::wstring(L"worktree: ") + what + L": " + Core::Json::FromUtf8(told.Error.substr(0, 400)));
        }
    }

    std::wstring Root()
    {
        // Beside a test's own settings.
        if (auto other = Core::DataOverride(); !other.empty()) return other + L"\\worktrees";
        PWSTR home{};
        std::wstring root;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) root = std::wstring(home) + L"\\.agentur\\worktrees";
        CoTaskMemFree(home);
        return root;
    }

    bool Holds(Record const& copy, std::wstring const& folder)
    {
        auto whole = Lower(copy.Folder), inside = Lower(folder);
        return inside == whole || inside.starts_with(whole + L"\\");
    }

    Made Make(std::wstring const& project, std::wstring const& name, std::wstring const& branch, bool remote)
    {
        Made made{ L"failed" };
        auto top = Git::Run(project, { L"rev-parse", L"--show-toplevel", L"--show-prefix" });
        // What it begins from: the commit checked out, or the branch's.
        auto ref = branch.empty() ? std::wstring(L"HEAD") : (remote ? L"refs/remotes/" : L"refs/heads/") + branch;
        auto head = Git::Run(project, { L"rev-parse", L"--verify", L"--quiet", ref + L"^{commit}" });
        auto lines = LinesOf(top.Text);
        auto commit = LinesOf(head.Text);
        if (!top.Ok || lines.empty())
        {
            Failed(L"no repository", top);
            return made;
        }
        if (!head.Ok || commit.empty())
        {
            if (branch.empty()) made.Problem = L"noCommit";
            else Failed(L"no such branch", head);
            return made;
        }
        // Of one that is there, git itself refuses it when it is checked out
        // somewhere already.
        auto local = remote ? branch.substr(branch.find(L'/') + 1) : branch;
        if (!branch.empty() && (local.empty() || (remote && local == branch) || branch.starts_with(L'-') || local.starts_with(L'-'))) return made;
        if (remote && Git::Run(project, { L"show-ref", L"--verify", L"--quiet", L"refs/heads/" + local }).Ok)
        {
            Trace::Log(L"worktree: a branch of that name is here already");
            return made;
        }
        auto wanted = Core::Git::NameFrom(name);
        if (wanted.empty()) wanted = L"copy";
        auto called = Core::Git::NameFrom(Core::Chat::FileName(project));
        auto place = Root() + L"\\" + (called.empty() ? L"project" : called);
        SHCreateDirectoryExW(nullptr, place.c_str(), nullptr);
        for (int number = 1; number < 100; ++number)
        {
            auto each = number == 1 ? wanted : wanted + L"-" + std::to_wstring(number);
            auto folder = place + L"\\" + each, fresh = L"agentur/" + each;
            if (IsThere(folder)) continue;
            Git::Output told;
            if (!branch.empty() && !remote) told = Git::Run(project, { L"worktree", L"add", folder, branch }, Long);
            else if (remote) told = Git::Run(project, { L"worktree", L"add", L"--track", L"-b", local, folder, ref }, Long);
            else if (Git::Run(project, { L"show-ref", L"--verify", L"--quiet", L"refs/heads/" + fresh }).Ok) continue;
            else told = Git::Run(project, { L"worktree", L"add", L"-b", fresh, folder, commit[0] }, Long);
            if (!told.Ok)
            {
                Failed(L"could not be made", told);
                return made;
            }
            made.Problem.clear();
            // A branch that was there before is not Agentur's to take away.
            made.Copy = { folder, project, branch.empty() ? fresh : local, commit[0], branch.empty() || remote };
            made.Folder = folder;
            if (lines.size() > 1 && !lines[1].empty()) made.Folder += L"\\" + lines[1].substr(0, lines[1].find_last_not_of(L'/') + 1);
            std::replace(made.Folder.begin(), made.Folder.end(), L'/', L'\\');
            Trace::Log(L"worktree: made in " + std::to_wstring(told.Took) + L" ms");
            return made;
        }
        return made;
    }

    State Look(Record const& copy)
    {
        State state;
        if (!Ours(copy)) return state;
        // It may be gone already, and then there is nothing to lose.
        auto status = Git::Run(copy.Folder, { L"status", L"--porcelain=v2", L"--branch", L"--untracked-files=all", L"-z" });
        auto lines = Git::Run(copy.Folder, { L"diff", L"HEAD", L"--numstat", L"-z", L"--no-ext-diff", L"--no-textconv" });
        // On no other branch, here or on a server, and on no tag.
        auto alone = Git::Run(copy.Folder, { L"log", L"HEAD", L"--not", L"--exclude=" + copy.Branch, L"--branches", L"--remotes", L"--tags", L"-n", std::to_wstring(MostCommits), L"--format=%s", L"--" });
        if (!status.Ok || !lines.Ok || !alone.Ok)
        {
            Failed(L"could not be looked at", status.Ok ? alone : status);
            return state;
        }
        auto now = Core::Git::ParseStatus(status.Text, MostListed);
        for (auto const& each : now.Files) state.Files.push_back(each.Path);
        state.FileCount = now.Total;
        state.Commits = LinesOf(alone.Text);
        state.Seen = now.Commit + L" " + std::to_wstring(std::hash<std::string>{}(status.Text + lines.Text));
        state.Ok = true;
        return state;
    }

    std::wstring Remove(Record const& copy, bool branch, std::wstring const& seen)
    {
        if (!Ours(copy)) return L"failed";
        if (IsThere(copy.Folder))
        {
            auto now = Look(copy);
            if (!now.Ok) return L"failed";
            if (now.Seen != seen) return L"changed";
            // Windows does not let a folder be moved while something in it is
            // open. Found out here, before half of it is gone.
            auto aside = copy.Folder + L".moving";
            bool moved = false;
            for (int time = 0; time < 10 && !moved; ++time)
            {
                moved = MoveFileExW(copy.Folder.c_str(), aside.c_str(), 0) != 0;
                // The agent's process may be just ending.
                if (!moved) Sleep(200);
            }
            if (!moved) return L"open";
            if (!MoveFileExW(aside.c_str(), copy.Folder.c_str(), 0))
            {
                Trace::Log(L"worktree: could not be moved back (" + std::to_wstring(GetLastError()) + L")");
                return L"failed";
            }
            auto told = Git::Run(copy.Project, { L"worktree", L"remove", L"--force", copy.Folder }, Long);
            if (!told.Ok)
            {
                Failed(L"could not be removed", told);
                return L"failed";
            }
        }
        else Git::Run(copy.Project, { L"worktree", L"prune" });
        if (branch)
            if (auto told = Git::Run(copy.Project, { L"branch", L"-D", L"--", copy.Branch }); !told.Ok) Failed(L"its branch is still there", told);
        return {};
    }

    bool Forsake(Record const& copy)
    {
        if (!Ours(copy)) return false;
        auto status = Git::Run(copy.Folder, { L"status", L"--porcelain=v2", L"--branch", L"--untracked-files=all", L"--ignored", L"-z" });
        auto now = Core::Git::ParseStatus(status.Text);
        // "!" is an ignored file, which ParseStatus leaves out.
        if (!status.Ok || now.Total || now.Commit != copy.Base || now.Branch != copy.Branch || status.Text.find(std::string("\0! ", 3)) != std::string::npos) return false;
        // Without --force git itself refuses when there is anything in it.
        auto told = Git::Run(copy.Project, { L"worktree", L"remove", copy.Folder }, Long);
        if (!told.Ok)
        {
            Failed(L"an unused one could not be removed", told);
            return false;
        }
        if (copy.Own) Git::Run(copy.Project, { L"branch", L"-d", L"--", copy.Branch });
        Trace::Log(L"worktree: removed an unused one");
        return true;
    }
}
