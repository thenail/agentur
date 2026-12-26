#pragma once

#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace Agentur::Native
{
    /// A Windows job object: whatever is started in it stays in it, with all
    /// that it starts, and ends with it. One for each agent, in one for its
    /// project, in one for all of them (DESIGN.md sections 3 and 8).
    class Job
    {
    public:
        Job();
        ~Job();
        Job(Job const&) = delete;
        Job& operator=(Job const&) = delete;

        HANDLE Handle() const { return m_job; }
        /// Ends all that runs in it, now.
        void End();

        /// Hundredths of a percent of the outer job's share, or of the PC;
        /// 0 is no limit. This and the others take effect at once, on what
        /// already runs too, and give false when Windows refuses.
        bool LimitCpu(int rate);
        /// Bytes that may be reserved; 0 is no limit.
        bool LimitMemory(unsigned long long bytes);

        /// Processor time of all that has run in it, in seconds.
        double Seconds() const;
        std::vector<DWORD> Processes() const;
        /// Also for one that is just ending.
        bool Has(HANDLE process) const;

    private:
        HANDLE m_job{};
        unsigned long long m_memory{ 0 };
        int m_rate{ 0 };
    };

    /// What Windows tells of jobs, on a thread of its own.
    class JobNews
    {
    public:
        struct Events
        {
            /// A process has run in it for five seconds.
            std::function<void(ULONG_PTR job, DWORD process)> Stays;
            /// Something in it was refused memory.
            std::function<void(ULONG_PTR job)> NoMemory;
        };
        explicit JobNews(Events events);
        ~JobNews();
        JobNews(JobNews const&) = delete;
        JobNews& operator=(JobNews const&) = delete;

        /// key: what the events call it; not 0.
        bool Follow(Job const& job, ULONG_PTR key);

    private:
        struct Started
        {
            ULONGLONG Due{ 0 };
            ULONG_PTR Job{ 0 };
            DWORD Process{ 0 };
            long long Began{ 0 };
        };

        Events m_events;
        HANDLE m_port{};
        std::thread m_thread;
    };

    /// Behind the user's own programs or not. What it starts from then on is
    /// the same, since Windows hands the lower priority down.
    void Lower(DWORD process, bool on);
    /// Its program; empty when it has ended.
    std::wstring ProgramOf(DWORD process);
}
