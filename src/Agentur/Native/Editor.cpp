#include "pch.h"
#include "Native/Editor.h"
#include "Native/Shell.h"
#include "Programs.h"
#include <shlwapi.h>

namespace Agentur::Native::Editor
{
    namespace
    {
        std::wstring Expand(wchar_t const* text)
        {
            wchar_t path[MAX_PATH]{};
            ExpandEnvironmentStringsW(text, path, MAX_PATH);
            return path;
        }

        bool IsFile(std::wstring const& path)
        {
            auto found = GetFileAttributesW(path.c_str());
            return found != INVALID_FILE_ATTRIBUTES && !(found & FILE_ATTRIBUTE_DIRECTORY);
        }

        /// From the Store's package, outside of it: what is installed or
        /// written from there is to be where other programs see it.
        bool Start(std::wstring const& program, std::vector<std::wstring> const& arguments, DWORD flags = 0, wchar_t const* folder = nullptr)
        {
            auto command = Core::Process::CommandLine(program, arguments);
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup.StartupInfo);
            DWORD policy = PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE;
            std::vector<BYTE> memory;
            if (Shell::IsPackaged())
            {
                SIZE_T size = 0;
                InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
                memory.resize(size);
                auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
                if (InitializeProcThreadAttributeList(list, 1, 0, &size) &&
                    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY, &policy, sizeof(policy), nullptr, nullptr))
                {
                    startup.StartupInfo.cb = sizeof(startup);
                    startup.lpAttributeList = list;
                    flags |= EXTENDED_STARTUPINFO_PRESENT;
                }
            }
            PROCESS_INFORMATION process{};
            bool started = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, flags, nullptr, folder, &startup.StartupInfo, &process);
            if (startup.lpAttributeList) DeleteProcThreadAttributeList(startup.lpAttributeList);
            if (!started) return false;
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            return true;
        }

        std::wstring Code()
        {
            for (auto candidate : { LR"(%LOCALAPPDATA%\Programs\Microsoft VS Code\Code.exe)", LR"(%ProgramFiles%\Microsoft VS Code\Code.exe)" })
                if (auto code = Expand(candidate); IsFile(code)) return code;
            return {};
        }

        /// The file that a place in a text stands for, and the line in it;
        /// empty when it is not there.
        std::wstring Locate(std::wstring const& place, std::wstring const& folder, std::wstring& line)
        {
            auto path = place;
            // As in an address: "file:///c:/a%20b.md#heading".
            if (_wcsnicmp(path.c_str(), L"file:///", 8) == 0) path.erase(0, 8);
            if (path.find(L'%') != std::wstring::npos)
            {
                auto plain = path;
                auto size = static_cast<DWORD>(plain.size() + 1);
                if (SUCCEEDED(UrlUnescapeW(plain.data(), nullptr, &size, URL_UNESCAPE_INPLACE | URL_UNESCAPE_AS_UTF8))) path = plain.c_str();
            }
            std::replace(path.begin(), path.end(), L'/', L'\\');
            // "a.cpp:12", "a.cpp:12:5", "a.cpp:12-20" and "a.cpp#L12" - but not the C: before.
            for (int times = 0; times < 2; ++times)
            {
                auto mark = path.find_last_of(L":#");
                if (mark == std::wstring::npos || mark <= 1) break;
                auto from = mark + 1;
                if (from < path.size() && path[from] == L'L') ++from;
                auto end = path.find_first_not_of(L"0123456789", from);
                if (from < path.size() && end != from)
                {
                    line = path.substr(from, end == std::wstring::npos ? end : end - from);
                    path.resize(mark);
                }
            }
            bool whole = path.size() > 2 && (path[1] == L':' || path.starts_with(L"\\\\"));
            if (!whole) path = folder + L"\\" + path;
            // Another computer would be sent the user's sign-in for asking.
            if (path.starts_with(L"\\\\") && !folder.starts_with(L"\\\\")) return {};
            if (auto heading = path.rfind(L'#'); !IsFile(path) && heading != std::wstring::npos) path.resize(heading);
            if (!IsFile(path)) return {};
            return path;
        }
    }

    bool HasEditor() { return !Code().empty(); }

    bool OpenFolder(std::wstring const& folder)
    {
        auto found = GetFileAttributesW(folder.c_str());
        if (found == INVALID_FILE_ATTRIBUTES || !(found & FILE_ATTRIBUTE_DIRECTORY)) return false;
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    }

    bool EditFolder(std::wstring const& folder)
    {
        auto code = Code();
        return !code.empty() && Start(code, { folder });
    }

    bool InTerminal(std::wstring const& program, std::vector<std::wstring> const& arguments, std::wstring const& folder)
    {
        auto terminal = Expand(LR"(%LOCALAPPDATA%\Microsoft\WindowsApps\wt.exe)");
        if (GetFileAttributesW(terminal.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            // A ; would begin another command of the terminal's own.
            auto escaped = [](std::wstring text)
            {
                for (size_t at = 0; (at = text.find(L';', at)) != std::wstring::npos; at += 2) text.insert(at, 1, L'\\');
                return text;
            };
            std::vector<std::wstring> all{ L"-d", escaped(folder), escaped(program) };
            for (auto const& each : arguments) all.push_back(escaped(each));
            if (Start(terminal, all)) return true;
        }
        return Start(program, arguments, CREATE_NEW_CONSOLE, folder.c_str());
    }

    bool IsThere(std::wstring const& place, std::wstring const& folder)
    {
        // Nobody has clicked on it: another computer is not to be asked.
        auto slash = [](wchar_t c) { return c == L'\\' || c == L'/'; };
        if (place.size() < 2 || (slash(place[0]) && slash(place[1])) || place.find(L'%') != std::wstring::npos || _wcsnicmp(place.c_str(), L"file:", 5) == 0) return false;
        std::wstring line;
        return !Locate(place, folder, line).empty();
    }

    std::wstring Find(std::wstring const& place, std::wstring const& folder, std::wstring& line) { return Locate(place, folder, line); }

    bool Open(std::wstring const& place, std::wstring const& folder)
    {
        std::wstring line;
        auto path = Locate(place, folder, line);
        if (path.empty()) return false;
        if (auto code = Code(); !code.empty()) return Start(code, { L"--goto", line.empty() ? path : path + L":" + line });
        return Start(Expand(LR"(%SystemRoot%\System32\notepad.exe)"), { path });
    }

    bool OpenLink(std::wstring const& address)
    {
        bool safe = false;
        for (std::wstring_view scheme : { L"https://", L"http://", L"mailto:" })
            safe = safe || _wcsnicmp(address.c_str(), scheme.data(), scheme.size()) == 0;
        return safe && reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    }
}
