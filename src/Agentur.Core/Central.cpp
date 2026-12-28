#include "pch.h"
#include "Central.h"
#include "Json.h"
#include "Settings.h"
#include <ShlObj.h>
#include <filesystem>
#include <fstream>

namespace Agentur::Core::Central
{
    std::wstring Folder()
    {
        static constexpr wchar_t Name[] = L"\\all-projects";
        // Beside a test's own settings.
        if (auto other = DataOverride(); !other.empty()) return other + Name;
        // With the worktrees, where agents can work also when Agentur is from
        // the Store: what a Store app keeps under AppData is not for others.
        static std::wstring const place = []
        {
            PWSTR home{};
            std::wstring path;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) path = std::wstring(home) + L"\\.agentur" + Name;
            CoTaskMemFree(home);
            return path;
        }();
        return place;
    }

    bool Is(std::wstring_view folder)
    {
        while (!folder.empty() && folder.back() == L'\\') folder.remove_suffix(1);
        auto ours = Folder();
        return !ours.empty() && folder.size() == ours.size() && _wcsnicmp(folder.data(), ours.c_str(), ours.size()) == 0;
    }

    bool Make()
    {
        std::error_code failed;
        std::filesystem::create_directories(Folder(), failed);
        return std::filesystem::is_directory(Folder(), failed);
    }

    std::wstring NameOf(std::wstring const& folder, Chat::Say const& say, bool full)
    {
        return Is(folder) ? say(full ? L"AllProjectsFull" : L"AllProjects", {}) : Chat::FileName(folder);
    }

    std::wstring About(std::vector<std::wstring> const& projects)
    {
        std::wstring text = L"This conversation is not about one project. The user started it in Agentur, under \"All projects\", for what concerns several of their projects or how they work with agents in general. "
                            L"The folder you are in is Agentur's own and is empty: do not look for a project there, and put nothing of the user's in it.\n";
        if (projects.empty()) return text + L"The user has no projects in Agentur yet.\n";
        text += L"\nThe user's projects in Agentur:\n";
        for (auto const& each : projects) text += L"- " + each + L"\n";
        return text + L"\nTheir instructions (CLAUDE.md, AGENTS.md and the like) are not read for you: read a project's own before you change anything in it. "
                      L"Change only the projects that the request concerns, and say which ones you changed.\n";
    }

    bool WriteRules(std::wstring const& folder, std::wstring const& about)
    {
        namespace fs = std::filesystem;
        auto text = Json::ToUtf8(L"---\napplyTo: \"**\"\n---\n# All of the user's projects\n\n" + about);
        auto path = fs::path(folder) / L".github" / L"instructions" / L"projects.instructions.md";
        std::error_code failed;
        fs::create_directories(path.parent_path(), failed);
        {
            std::ifstream file(path, std::ios::binary);
            // An agent may be reading it, so it is left alone when it is right.
            if (file && std::string(std::istreambuf_iterator<char>(file), {}) == text) return true;
        }
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        return file.flush().good();
    }
}
