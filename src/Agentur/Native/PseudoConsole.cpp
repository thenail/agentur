#include "pch.h"
#include "Native/PseudoConsole.h"
#include "Native/ChildProcess.h"
#include "Native/Shell.h"
#include "Programs.h"

namespace Agentur::Native
{
    namespace
    {
        void Close(HANDLE& handle)
        {
            if (handle) CloseHandle(std::exchange(handle, nullptr));
        }
    }

    PseudoConsole::PseudoConsole(Options options) : m_options(std::move(options))
    {
        // The console has its own copies of the ends it uses; ours are closed
        // once it is made, or the output would never read as ended.
        HANDLE theirInput{}, theirOutput{};
        bool ok = CreatePipe(&theirInput, &m_input, nullptr, 0) && CreatePipe(&m_output, &theirOutput, nullptr, 0);
        if (ok)
        {
            auto made = CreatePseudoConsole({ m_options.Columns, m_options.Rows }, theirInput, theirOutput, 0, &m_console);
            ok = SUCCEEDED(made);
            if (!ok) m_error = static_cast<DWORD>(made);
        }
        Close(theirInput);
        Close(theirOutput);

        m_job = std::make_shared<Job>();
        ok = ok && m_job->Handle();
        std::vector<HANDLE> jobs;
        for (auto const& each : m_options.Within)
            if (each->Handle()) jobs.push_back(each->Handle());
        jobs.push_back(m_job->Handle());

        DWORD policy = PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE;
        DWORD count = Shell::IsPackaged() ? 3 : 2;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, count, 0, &size);
        std::vector<BYTE> memory(size);
        auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        bool listed = false;
        auto list = [&](size_t jobCount)
        {
            if (listed) DeleteProcThreadAttributeList(attributes);
            listed = InitializeProcThreadAttributeList(attributes, count, 0, &size) != 0;
            return listed &&
                   UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, m_console, sizeof(m_console), nullptr, nullptr) &&
                   UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs.data() + jobs.size() - jobCount, jobCount * sizeof(HANDLE), nullptr, nullptr) &&
                   (count < 3 || UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY, &policy, sizeof(policy), nullptr, nullptr));
        };
        ok = ok && list(jobs.size());

        PROCESS_INFORMATION process{};
        if (ok)
        {
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            // With no handles of its own: it is not to have the host's.
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.lpAttributeList = attributes;
            auto environment = EnvironmentWith(m_options.Environment);
            auto command = Core::Process::Quote(m_options.Program) + (m_options.Arguments.empty() ? L"" : L" " + m_options.Arguments);
            auto start = [&]
            {
                // Ctrl+C is to stop what runs in it. Whether it is ignored is inherited, also
                // from what started Agentur, and what runs there would never end by it.
                SetConsoleCtrlHandler(nullptr, FALSE);
                return CreateProcessW(m_options.Program.c_str(), command.data(), nullptr, nullptr, FALSE,
                                      EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, environment.data(),
                                      m_options.Folder.empty() ? nullptr : m_options.Folder.c_str(), &startup.StartupInfo, &process) != 0;
            };
            ok = start();
            // Better without the project's limits than not at all.
            if (!ok && jobs.size() > 1)
            {
                m_error = GetLastError();
                ok = list(1) && start();
            }
        }
        if (!ok && !m_error) m_error = GetLastError();
        if (listed) DeleteProcThreadAttributeList(attributes);
        if (!ok)
        {
            Release();
            Close(m_input);
            Close(m_output);
            return;
        }
        CloseHandle(process.hThread);
        m_process = process.hProcess;
        m_reader = std::thread([this] { Read(); });
        m_watcher = std::thread([this] { Watch(); });
    }

    PseudoConsole::~PseudoConsole()
    {
        // All that runs in it ends, upon which the watcher closes the console,
        // and the reader comes to the end of what it wrote.
        if (m_job) m_job->End();
        if (m_watcher.joinable()) m_watcher.join();
        Release();
        if (m_reader.joinable()) m_reader.join();
        {
            std::lock_guard lock(m_lock);
            Close(m_input);
        }
        Close(m_output);
        Close(m_process);
    }

    void PseudoConsole::Release()
    {
        HPCON console{};
        {
            std::lock_guard lock(m_lock);
            console = std::exchange(m_console, nullptr);
        }
        // Waits, on older Windows, until what it has written is read: the
        // reader goes on meanwhile.
        if (console) ClosePseudoConsole(console);
    }

    bool PseudoConsole::Write(std::string_view bytes)
    {
        std::lock_guard lock(m_lock);
        if (!m_input || !m_console) return false;
        size_t at = 0;
        while (at < bytes.size())
        {
            DWORD written = 0;
            if (!WriteFile(m_input, bytes.data() + at, static_cast<DWORD>(bytes.size() - at), &written, nullptr)) return false;
            at += written;
        }
        return true;
    }

    void PseudoConsole::Resize(short columns, short rows)
    {
        std::lock_guard lock(m_lock);
        if (m_console && columns > 0 && rows > 0) ResizePseudoConsole(m_console, { columns, rows });
    }

    bool PseudoConsole::Also(std::wstring const& program, std::wstring const& arguments)
    {
        std::lock_guard lock(m_lock);
        if (!m_console || !m_job || !m_job->Handle()) return false;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
        std::vector<BYTE> memory(size);
        auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        if (!InitializeProcThreadAttributeList(attributes, 2, 0, &size)) return false;
        HANDLE job = m_job->Handle();
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.lpAttributeList = attributes;
        PROCESS_INFORMATION process{};
        auto command = Core::Process::Quote(program) + L" " + arguments;
        bool ok = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, m_console, sizeof(m_console), nullptr, nullptr) &&
                  UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr) &&
                  CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &process);
        DeleteProcThreadAttributeList(attributes);
        if (!ok) return false;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }

    std::optional<DWORD> PseudoConsole::Code() const
    {
        DWORD code = 0;
        if (!m_process || WaitForSingleObject(m_process, 0) != WAIT_OBJECT_0 || !GetExitCodeProcess(m_process, &code)) return std::nullopt;
        return code;
    }

    void PseudoConsole::Watch()
    {
        // The console stays while the program is there, and its output with it.
        WaitForSingleObject(m_process, INFINITE);
        Release();
    }

    void PseudoConsole::Read()
    {
        std::vector<char> buffer(64 * 1024);
        DWORD read = 0;
        while (ReadFile(m_output, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0)
            if (m_options.Output) m_options.Output({ buffer.data(), read });
        if (m_options.Closed) m_options.Closed();
    }
}
