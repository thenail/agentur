#include "pch.h"
#include "Usage/Owners.h"
#include <algorithm>
#include <map>

namespace Agentur::Core::Usage
{
    namespace
    {
        /// "C:\Dev\One" and what is below, and "C:\Dev\One-two", but not
        /// "C:\Dev\Ones".
        bool Within(std::wstring const& path, std::wstring const& folder)
        {
            auto length = folder.size();
            while (length && folder[length - 1] == L'\\') --length;
            return length && path.size() >= length && (path.size() == length || path[length] == L'\\' || path[length] == L'-') &&
                   CompareStringOrdinal(path.c_str(), static_cast<int>(length), folder.c_str(), static_cast<int>(length), TRUE) == CSTR_EQUAL;
        }

        /// A project may be in the folder of another: the innermost counts.
        long long Of(std::wstring const& path, Folders const& folders)
        {
            long long project = 0;
            size_t longest = 0;
            for (auto const& [id, folder] : folders)
                if (folder.size() > longest && Within(path, folder))
                {
                    project = id;
                    longest = folder.size();
                }
            return project;
        }
    }

    void AddFolders(Folders& folders, long long project, std::wstring const& folder, std::vector<std::wstring> const& data)
    {
        folders.emplace_back(project, folder);
        auto whole = folder;
        while (!whole.empty() && whole.back() == L'\\') whole.pop_back();
        auto name = whole.substr(whole.find_last_of(L'\\') + 1);
        // C:\ itself, or a name that Windows and others have there too.
        if (name.empty() || name.back() == L':') return;
        for (auto taken : { L"Temp", L"Programs", L"Packages", L"Microsoft" })
            if (_wcsicmp(name.c_str(), taken) == 0) return;
        for (auto const& each : data)
            if (!each.empty()) folders.emplace_back(project, each + L"\\" + name);
    }

    std::vector<long long> Owners(std::vector<Runs> const& programs, Folders const& folders)
    {
        std::map<unsigned long, size_t> at;
        std::vector<long long> owners;
        for (size_t i = 0; i < programs.size(); ++i)
        {
            at[programs[i].Id] = i;
            auto project = Of(programs[i].Folder, folders);
            owners.push_back(project ? project : Of(programs[i].Path, folders));
        }
        auto own = owners;
        for (size_t i = 0; i < programs.size(); ++i)
        {
            auto child = i;
            for (int steps = 0; !owners[i] && steps < 64; ++steps)
            {
                auto parent = at.find(programs[child].Parent);
                // Younger than its child: another one with the same number.
                if (parent == at.end() || parent->second == child || programs[parent->second].Began > programs[child].Began) break;
                child = parent->second;
                owners[i] = own[child];
            }
        }
        return owners;
    }
}
