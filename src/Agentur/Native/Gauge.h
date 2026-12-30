#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "Native/Job.h"
#include "Usage/Meter.h"
#include "Usage/Owners.h"

namespace Agentur::Native
{
    /// Reads how much of the PC the agents, the projects, Agentur itself and
    /// all else take (Core::Usage). Only one thread at a time.
    class Gauge
    {
    public:
        struct Agent
        {
            std::wstring Conversation;
            long long Project{ 0 };
            int Run{ 0 };
            std::shared_ptr<Job> In;
            /// Core::Usage::Group::Commands.
            std::vector<Core::Usage::Command> Commands;
        };

        Gauge() = default;
        ~Gauge();
        Gauge(Gauge const&) = delete;
        Gauge& operator=(Gauge const&) = delete;

        /// within: the job all agents are in. all: with every other program
        /// and the graphics card, which are only for when somebody looks;
        /// then folders are those of the projects.
        Core::Usage::Reading Read(std::vector<Agent> const& agents, Job const& within, bool all, Core::Usage::Folders const& folders);

        /// In bytes.
        static double MemoryOfPc();

    private:
        std::optional<Core::Usage::Process> ReadProcess(DWORD id);
        std::wstring const& NameOf(std::wstring const& path);
        /// A program as Windows lists it, and the number of its parent.
        struct Listed
        {
            Core::Usage::Process Is;
            DWORD Parent{ 0 };
            /// Its file, without the folder.
            std::wstring File;
        };
        /// All that runs, in one go: that takes a few milliseconds, and asking
        /// each for the same takes many times that.
        static std::vector<Listed> All();
        /// Agentur's own: this process and all that comes from it.
        static std::set<DWORD> Own(std::vector<Listed> const& all, std::set<DWORD> const& agents);
        /// Where a program's file is and which folder it works in. Its command
        /// line is next to that, and is never read: it can hold secrets.
        struct Place
        {
            long long Began{ 0 };
            double At{ 0 };
            std::wstring Path, Folder;
        };
        Place const& PlaceOf(Listed const& program, double now);
        bool ReadGpu(std::map<DWORD, std::map<std::wstring, double>>& engines);

        std::map<std::wstring, std::wstring> m_names;
        std::map<DWORD, Place> m_places;
        void* m_query{};
        void* m_counter{};
    };
}
