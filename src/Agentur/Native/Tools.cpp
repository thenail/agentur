#include "pch.h"
#include "Native/Tools.h"
#include "Native/ChildProcess.h"
#include "Json.h"
#include "Programs.h"
#include "Trace.h"

namespace Agentur::Native::Tools
{
    namespace
    {
        constexpr DWORD TimeoutMs = 15'000;

        std::wstring Expand(std::wstring const& text)
        {
            DWORD length = ExpandEnvironmentStringsW(text.c_str(), nullptr, 0);
            std::wstring expanded(length, L'\0');
            length = ExpandEnvironmentStringsW(text.c_str(), expanded.data(), length);
            expanded.resize(length ? length - 1 : 0);
            return expanded;
        }

        std::wstring RegistryPath(HKEY root, wchar_t const* key)
        {
            DWORD size = 0;
            constexpr DWORD flags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
            if (RegGetValueW(root, key, L"Path", flags, nullptr, nullptr, &size) != ERROR_SUCCESS) return {};
            std::wstring value(size / sizeof(wchar_t) + 1, L'\0');
            size = static_cast<DWORD>(value.size() * sizeof(wchar_t));
            if (RegGetValueW(root, key, L"Path", flags, nullptr, value.data(), &size) != ERROR_SUCCESS) return {};
            value.resize(wcslen(value.c_str()));
            return Expand(value);
        }

        std::optional<std::wstring> VersionOf(std::wstring const& path)
        {
            auto told = Output(path, { L"--version" });
            return told ? Core::Process::ParseVersion(Core::Json::FromUtf8(*told)) : std::nullopt;
        }
    }

    std::optional<std::string> Output(std::wstring const& program, std::vector<std::wstring> const& arguments)
    {
        std::mutex lock;
        std::string output;
        ChildProcess::Options options;
        options.Program = program;
        options.Arguments = arguments;
        options.Line = [&](std::string_view line)
        {
            std::lock_guard guard(lock);
            output.append(line).append("\n");
        };
        std::condition_variable ended;
        bool closed = false;
        options.Closed = [&]
        {
            std::lock_guard guard(lock);
            closed = true;
            ended.notify_all();
        };

        ChildProcess process(std::move(options));
        if (!process.Started()) return std::nullopt;
        process.CloseInput();

        std::unique_lock guard(lock);
        if (!ended.wait_for(guard, std::chrono::milliseconds(TimeoutMs), [&] { return closed; }))
            return std::nullopt;
        return output;
    }

    std::optional<Tool> Find(std::wstring const& file, std::vector<std::wstring> const& usual, std::wstring const& chosen)
    {
        if (!chosen.empty())
            if (auto version = VersionOf(chosen)) return Tool{ chosen, *version };
        auto folders = Core::Process::SplitPath(
            RegistryPath(HKEY_CURRENT_USER, L"Environment") + L";" +
            RegistryPath(HKEY_LOCAL_MACHINE, LR"(SYSTEM\CurrentControlSet\Control\Session Manager\Environment)"));
        for (auto const& folder : usual) folders.push_back(Expand(folder));

        for (auto const& folder : folders)
        {
            auto path = folder + (folder.back() == L'\\' ? L"" : L"\\") + file;
            auto found = GetFileAttributesW(path.c_str());
            if (found == INVALID_FILE_ATTRIBUTES || (found & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (auto version = VersionOf(path)) return Tool{ path, *version };
            Trace::Log(L"tools: " + file + L" found, but it gave no version");
        }
        return std::nullopt;
    }
}
