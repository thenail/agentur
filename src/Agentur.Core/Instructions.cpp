#include "pch.h"
#include "Instructions.h"
#include "Json.h"
#include <ShlObj.h>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace Agentur::Core::Instructions
{
    namespace fs = std::filesystem;

    namespace
    {
        bool IsFile(fs::path const& path)
        {
            std::error_code failed;
            return fs::is_regular_file(path, failed);
        }

        /// The .md files in a folder and below, by name, a few hundred at most.
        std::vector<fs::path> Under(fs::path const& folder, std::wstring_view ending)
        {
            constexpr int MostSeen = 500;
            std::vector<fs::path> found;
            std::error_code failed;
            int seen = 0;
            for (fs::recursive_directory_iterator each(folder, fs::directory_options::skip_permission_denied, failed), end; !failed && each != end && ++seen < MostSeen; each.increment(failed))
            {
                std::error_code none;
                auto name = each->path().filename().wstring();
                if (each->is_regular_file(none) && name.size() > ending.size() && _wcsicmp(name.c_str() + name.size() - ending.size(), ending.data()) == 0) found.push_back(each->path());
            }
            std::sort(found.begin(), found.end());
            return found;
        }
    }

    std::vector<File> In(std::wstring const& folder, std::wstring const& home, std::wstring const& claude)
    {
        std::vector<File> files;
        auto add = [&](fs::path const& path, std::vector<std::wstring> agents, bool everywhere)
        {
            if (!agents.empty() && IsFile(path)) files.push_back({ path.wstring(), std::move(agents), everywhere });
        };
        if (!folder.empty())
        {
            fs::path here(folder);
            // OpenCode reads CLAUDE.md only where there is no AGENTS.md.
            bool agentsFile = IsFile(here / L"AGENTS.md");
            add(here / L"CLAUDE.md", agentsFile ? std::vector<std::wstring>{ L"claude", L"copilot" } : std::vector<std::wstring>{ L"claude", L"copilot", L"opencode" }, false);
            add(here / L".claude" / L"CLAUDE.md", { L"claude" }, false);
            add(here / L"CLAUDE.local.md", { L"claude" }, false);
            for (auto const& each : Under(here / L".claude" / L"rules", L".md")) add(each, { L"claude" }, false);
            add(here / L"AGENTS.md", { L"copilot", L"opencode" }, false);
            add(here / L".github" / L"copilot-instructions.md", { L"copilot" }, false);
            for (auto const& each : Under(here / L".github" / L"instructions", L".instructions.md")) add(each, { L"copilot" }, false);
            add(here / L"GEMINI.md", { L"copilot" }, false);
        }
        if (!home.empty())
        {
            fs::path own(home);
            auto openCode = own / L".config" / L"opencode" / L"AGENTS.md";
            bool openCodeOwn = IsFile(openCode);
            if (!claude.empty()) add(fs::path(claude) / L"CLAUDE.md", openCodeOwn ? std::vector<std::wstring>{ L"claude" } : std::vector<std::wstring>{ L"claude", L"opencode" }, true);
            add(own / L".copilot" / L"copilot-instructions.md", { L"copilot" }, true);
            add(openCode, { L"opencode" }, true);
        }
        return files;
    }

    std::wstring Home()
    {
        PWSTR path{};
        std::wstring home;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &path))) home = path;
        CoTaskMemFree(path);
        return home;
    }

    std::wstring ClaudeHome(std::wstring const& home)
    {
        wchar_t folder[MAX_PATH];
        auto length = GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", folder, MAX_PATH);
        if (length > 0 && length < MAX_PATH) return folder;
        return home.empty() ? home : home + L"\\.claude";
    }

    std::wstring About(std::wstring const& own)
    {
        auto first = own.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) return {};
        auto last = own.find_last_not_of(L" \t\r\n");
        return L"The user's own instructions for this project follow. They gave them to Agentur, the app you are started from, and they are not in the project's files: "
               L"do not look for them there, and do not write them into any file.\n\n" + own.substr(first, last - first + 1) + L"\n";
    }

    bool WriteRules(std::wstring const& folder, std::wstring const& about)
    {
        auto path = fs::path(folder) / L".github" / L"instructions" / L"project.instructions.md";
        std::error_code failed;
        if (about.empty())
        {
            fs::remove(path, failed);
            return !failed;
        }
        auto text = Json::ToUtf8(L"---\napplyTo: \"**\"\n---\n# The user's own instructions for this project\n\n" + about);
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

    std::wstring Join(std::vector<std::wstring> const& folders)
    {
        std::wstring text;
        for (auto const& each : folders) text += (text.empty() ? L"" : L"\n") + each;
        return text;
    }

    std::vector<std::wstring> Split(std::wstring const& text)
    {
        std::vector<std::wstring> folders;
        for (size_t at = 0; at < text.size();)
        {
            auto end = text.find(L'\n', at);
            if (end == std::wstring::npos) end = text.size();
            if (end > at) folders.push_back(text.substr(at, end - at));
            at = end + 1;
        }
        return folders;
    }
}
