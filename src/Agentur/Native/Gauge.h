#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "Native/Job.h"
#include "Usage/Meter.h"

namespace Agentur::Native
{
    /// Reads how much of the PC the agents and Agentur itself take
    /// (Core::Usage). Only one thread at a time.
    class Gauge
    {
    public:
        struct Agent
        {
            std::wstring Conversation;
            long long Project{ 0 };
            int Run{ 0 };
            std::shared_ptr<Job> In;
        };

        Gauge() = default;
        ~Gauge();
        Gauge(Gauge const&) = delete;
        Gauge& operator=(Gauge const&) = delete;

        /// within: the job all agents are in. all: with Agentur's own
        /// processes and the graphics card, which take longer to read, and
        /// are only for when somebody looks.
        Core::Usage::Reading Read(std::vector<Agent> const& agents, Job const& within, bool all);

        /// In bytes.
        static double MemoryOfPc();

    private:
        std::optional<Core::Usage::Process> ReadProcess(DWORD id);
        std::wstring const& NameOf(std::wstring const& path);
        /// Agentur's, without the agents, those just ending or starting too.
        static std::vector<DWORD> Own(Job const& agents);
        bool ReadGpu(std::map<DWORD, std::map<std::wstring, double>>& engines);

        std::map<std::wstring, std::wstring> m_names;
        void* m_query{};
        void* m_counter{};
    };
}
