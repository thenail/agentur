#include "pch.h"
#include "Native/Job.h"
#include <deque>

namespace Agentur::Native
{
    namespace
    {
        constexpr ULONGLONG Staying = 5000;

        /// 0 when it is not running.
        long long BeganAt(DWORD process)
        {
            auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
            if (!handle) return 0;
            FILETIME began{}, ended{}, kernel{}, user{};
            bool runs = GetProcessTimes(handle, &began, &ended, &kernel, &user) && !ended.dwHighDateTime;
            CloseHandle(handle);
            return runs ? (static_cast<long long>(began.dwHighDateTime) << 32) | began.dwLowDateTime : 0;
        }
    }

    Job::Job() : m_job(CreateJobObjectW(nullptr, nullptr))
    {
        // LimitMemory sets this too.
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (m_job) SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }

    Job::~Job()
    {
        if (m_job) CloseHandle(m_job);
    }

    void Job::End()
    {
        if (m_job) TerminateJobObject(m_job, 1);
    }

    bool Job::LimitCpu(int rate)
    {
        if (rate == m_rate) return true;
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION control{};
        if (rate)
        {
            control.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            control.CpuRate = static_cast<DWORD>(rate);
        }
        if (!m_job || !SetInformationJobObject(m_job, JobObjectCpuRateControlInformation, &control, sizeof(control))) return false;
        m_rate = rate;
        return true;
    }

    bool Job::LimitMemory(unsigned long long bytes)
    {
        if (bytes == m_memory) return true;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | (bytes ? JOB_OBJECT_LIMIT_JOB_MEMORY : 0);
        limits.JobMemoryLimit = static_cast<SIZE_T>(bytes);
        if (!m_job || !SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return false;
        m_memory = bytes;
        return true;
    }

    double Job::Seconds() const
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION all{};
        if (!m_job || !QueryInformationJobObject(m_job, JobObjectBasicAccountingInformation, &all, sizeof(all), nullptr)) return 0;
        return static_cast<double>(all.TotalUserTime.QuadPart + all.TotalKernelTime.QuadPart) / 1e7;
    }

    bool Job::Has(HANDLE process) const
    {
        BOOL inside = FALSE;
        return m_job && IsProcessInJob(process, m_job, &inside) && inside;
    }

    std::vector<DWORD> Job::Processes() const
    {
        // More may have started while there was no room for them.
        for (size_t room = 64; m_job && room <= 64 * 1024; room *= 4)
        {
            std::vector<BYTE> memory(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + room * sizeof(ULONG_PTR));
            auto list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(memory.data());
            if (!QueryInformationJobObject(m_job, JobObjectBasicProcessIdList, list, static_cast<DWORD>(memory.size()), nullptr))
            {
                if (GetLastError() == ERROR_MORE_DATA) continue;
                break;
            }
            if (list->NumberOfProcessIdsInList < list->NumberOfAssignedProcesses) continue;
            std::vector<DWORD> ids;
            for (DWORD i = 0; i < list->NumberOfProcessIdsInList; ++i) ids.push_back(static_cast<DWORD>(list->ProcessIdList[i]));
            return ids;
        }
        return {};
    }

    JobNews::JobNews(Events events) : m_events(std::move(events)), m_port(CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1))
    {
        m_thread = std::thread([this]
        {
            std::deque<Started> started;
            while (m_port)
            {
                auto now = GetTickCount64();
                DWORD what = 0, wait = started.empty() ? INFINITE : started.front().Due > now ? static_cast<DWORD>(started.front().Due - now) : 0;
                ULONG_PTR job = 0;
                OVERLAPPED* which = nullptr;
                if (GetQueuedCompletionStatus(m_port, &what, &job, &which, wait))
                {
                    if (!job) return;
                    auto process = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(which));
                    if (what == JOB_OBJECT_MSG_JOB_MEMORY_LIMIT) m_events.NoMemory(job);
                    // One that ended at once has no time any more.
                    else if (auto began = what == JOB_OBJECT_MSG_NEW_PROCESS ? BeganAt(process) : 0) started.push_back({ GetTickCount64() + Staying, job, process, began });
                }
                else if (GetLastError() != WAIT_TIMEOUT) return;
                for (now = GetTickCount64(); !started.empty() && started.front().Due <= now; started.pop_front())
                    // Its number may be another's by now.
                    if (auto const& each = started.front(); BeganAt(each.Process) == each.Began) m_events.Stays(each.Job, each.Process);
            }
        });
    }

    JobNews::~JobNews()
    {
        if (m_port) PostQueuedCompletionStatus(m_port, 0, 0, nullptr);
        m_thread.join();
        if (m_port) CloseHandle(m_port);
    }

    bool JobNews::Follow(Job const& job, ULONG_PTR key)
    {
        JOBOBJECT_ASSOCIATE_COMPLETION_PORT association{ reinterpret_cast<void*>(key), m_port };
        return m_port && job.Handle() && SetInformationJobObject(job.Handle(), JobObjectAssociateCompletionPortInformation, &association, sizeof(association));
    }

    void Lower(DWORD process, bool on)
    {
        auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, process);
        if (!handle) return;
        // One that has chosen another for itself keeps it.
        if (GetPriorityClass(handle) == static_cast<DWORD>(on ? NORMAL_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS))
            SetPriorityClass(handle, on ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
        CloseHandle(handle);
    }

    std::wstring ProgramOf(DWORD process)
    {
        auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) return {};
        std::wstring path(32 * 1024, L'\0');
        auto length = static_cast<DWORD>(path.size());
        path.resize(QueryFullProcessImageNameW(handle, 0, path.data(), &length) ? length : 0);
        CloseHandle(handle);
        return path;
    }
}
