#include "pch.h"
#include "Native/ChildProcess.h"
#include "Native/Shell.h"
#include "Lines.h"
#include "Programs.h"

namespace Agentur::Native
{
    namespace
    {
        constexpr size_t ErrorOutputKept = 8 * 1024;

        void Close(HANDLE& handle)
        {
            if (handle) CloseHandle(std::exchange(handle, nullptr));
        }

        /// This process's environment with some variables set, in the form
        /// CreateProcess takes: name=value, each ended by a null, and one more.
        std::wstring EnvironmentWith(std::vector<std::pair<std::wstring, std::wstring>> const& added)
        {
            std::map<std::wstring, std::wstring, decltype([](std::wstring const& a, std::wstring const& b)
                                                          { return _wcsicmp(a.c_str(), b.c_str()) < 0; })> all;
            auto own = GetEnvironmentStringsW();
            for (auto entry = own; entry && *entry; entry += wcslen(entry) + 1)
            {
                // Windows keeps some of its own as "=C:=C:\folder".
                std::wstring_view text(entry);
                auto split = text.find(L'=', 1);
                if (split != std::wstring_view::npos) all[std::wstring(text.substr(0, split))] = text.substr(split + 1);
            }
            if (own) FreeEnvironmentStringsW(own);
            for (auto const& [name, value] : added) all[name] = value;

            std::wstring block;
            for (auto const& [name, value] : all) block.append(name).append(L"=").append(value).push_back(L'\0');
            block.push_back(L'\0');
            return block;
        }

        /// A pipe with one end for the child to inherit and one for us.
        bool MakePipe(HANDLE& ours, HANDLE& theirs, bool weWrite)
        {
            SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
            HANDLE read{}, write{};
            if (!CreatePipe(&read, &write, &inherit, 64 * 1024)) return false;
            ours = weWrite ? write : read;
            theirs = weWrite ? read : write;
            return SetHandleInformation(ours, HANDLE_FLAG_INHERIT, 0) != 0;
        }
    }

    ChildProcess::ChildProcess(Options options) : m_options(std::move(options))
    {
        HANDLE childInput{}, childOutput{}, childErrors{};
        bool ok = MakePipe(m_input, childInput, true) && MakePipe(m_output, childOutput, false) &&
                  (m_options.ErrorsAsOutput ? DuplicateHandle(GetCurrentProcess(), childOutput, GetCurrentProcess(), &childErrors, 0, TRUE, DUPLICATE_SAME_ACCESS) != 0
                                            : MakePipe(m_errors, childErrors, false));

        m_job = std::make_shared<Job>();
        ok = ok && m_job->Handle();
        std::vector<HANDLE> jobs;
        for (auto const& each : m_options.Within)
            if (each->Handle()) jobs.push_back(each->Handle());
        jobs.push_back(m_job->Handle());

        // In the job from its first instruction, so nothing it starts can be
        // outside; and only these three handles inherited, or two agents
        // started together would hold each other's pipes open.
        HANDLE handles[]{ childInput, childOutput, childErrors };
        DWORD policy = PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE;
        DWORD count = Shell::IsPackaged() && !m_options.InsidePackage ? 3 : 2;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, count, 0, &size);
        std::vector<BYTE> memory(size);
        auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        bool listed = ok && InitializeProcThreadAttributeList(attributes, count, 0, &size);
        ok = listed &&
             UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles),
                                       nullptr, nullptr) &&
             UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs.data(), jobs.size() * sizeof(HANDLE), nullptr,
                                       nullptr) &&
             (count < 3 || UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY, &policy,
                                                     sizeof(policy), nullptr, nullptr));

        PROCESS_INFORMATION process{};
        if (ok)
        {
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = childInput;
            startup.StartupInfo.hStdOutput = childOutput;
            startup.StartupInfo.hStdError = childErrors;
            startup.lpAttributeList = attributes;

            auto environment = m_options.Environment.empty() ? std::wstring() : EnvironmentWith(m_options.Environment);
            auto command = m_options.Command.empty() ? Core::Process::CommandLine(m_options.Program, m_options.Arguments)
                                                     : Core::Process::Quote(m_options.Program) + L" " + m_options.Command;
            auto start = [&]
            {
                return CreateProcessW(m_options.Program.c_str(), command.data(), nullptr, nullptr, TRUE,
                                      EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                      environment.empty() ? nullptr : environment.data(),
                                      m_options.Folder.empty() ? nullptr : m_options.Folder.c_str(), &startup.StartupInfo,
                                      &process) != 0;
            };
            ok = start();
            // Better without the limits than not at all.
            if (!ok && jobs.size() > 1)
            {
                m_error = GetLastError();
                jobs.erase(jobs.begin(), jobs.end() - 1);
                DeleteProcThreadAttributeList(attributes);
                listed = InitializeProcThreadAttributeList(attributes, count, 0, &size) &&
                         UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) &&
                         UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs.data(), sizeof(HANDLE), nullptr, nullptr) &&
                         (count < 3 || UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY, &policy, sizeof(policy), nullptr, nullptr));
                ok = listed && start();
                m_unlimited = ok;
            }
        }
        if (!ok) m_error = GetLastError();
        if (listed) DeleteProcThreadAttributeList(attributes);

        // The child has its own copies; ours would keep the pipes from ever
        // reading as closed.
        Close(childInput);
        Close(childOutput);
        Close(childErrors);
        if (!ok) return;

        CloseHandle(process.hThread);
        m_process = process.hProcess;
        m_id = process.dwProcessId;
        m_lineReader = std::thread([this] { ReadLines(); });
        if (m_errors) m_errorReader = std::thread([this] { ReadErrors(); });
    }

    ChildProcess::~ChildProcess()
    {
        CloseInput();
        // Whatever still runs in it ends, which closes the pipes the readers
        // wait on. Said, since somebody may be measuring it just now.
        if (m_job) m_job->End();
        if (m_lineReader.joinable()) m_lineReader.join();
        if (m_errorReader.joinable()) m_errorReader.join();
        Close(m_output);
        Close(m_errors);
        Close(m_process);
    }

    bool ChildProcess::Write(std::string_view line)
    {
        std::lock_guard lock(m_inputLock);
        if (!m_input) return false;
        std::string bytes(line);
        bytes += '\n';
        size_t at = 0;
        while (at < bytes.size())
        {
            DWORD written = 0;
            if (!WriteFile(m_input, bytes.data() + at, static_cast<DWORD>(bytes.size() - at), &written, nullptr))
                return false;
            at += written;
        }
        return true;
    }

    bool ChildProcess::Owns(DWORD process) const
    {
        if (process == m_id) return true;
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        BOOL inside = FALSE;
        bool ours = handle && m_job && IsProcessInJob(handle, m_job->Handle(), &inside) && inside;
        if (handle) CloseHandle(handle);
        return ours;
    }

    void ChildProcess::CloseInput()
    {
        std::lock_guard lock(m_inputLock);
        Close(m_input);
    }

    std::optional<DWORD> ChildProcess::Wait(DWORD milliseconds) const
    {
        DWORD code = 0;
        if (!m_process || WaitForSingleObject(m_process, milliseconds) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(m_process, &code))
            return std::nullopt;
        return code;
    }

    std::string ChildProcess::ErrorOutput() const
    {
        std::lock_guard lock(m_errorsLock);
        return m_errorOutput;
    }

    void ChildProcess::ReadLines()
    {
        Core::LineSplitter lines;
        auto line = [this](std::string_view text) { if (m_options.Line) m_options.Line(text); };
        std::vector<char> buffer(64 * 1024);
        DWORD read = 0;
        while (ReadFile(m_output, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0)
        {
            if (m_options.Raw) m_options.Raw({ buffer.data(), read });
            else lines.Feed({ buffer.data(), read }, line);
        }
        lines.Finish(line);
        if (m_options.Closed) m_options.Closed();
    }

    void ChildProcess::ReadErrors()
    {
        char buffer[4096];
        DWORD read = 0;
        while (ReadFile(m_errors, buffer, sizeof(buffer), &read, nullptr) && read > 0)
        {
            std::lock_guard lock(m_errorsLock);
            m_errorOutput.append(buffer, read);
            if (m_errorOutput.size() > ErrorOutputKept)
                m_errorOutput.erase(0, m_errorOutput.size() - ErrorOutputKept);
        }
    }
}
