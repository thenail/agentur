#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>
#include <winrt/Windows.System.h>
#include "Json.h"
#include "Library.h"
#include "Native/Gauge.h"
#include "Settings.h"
#include "Store/Store.h"
#include "Ui/Taskbar.h"

namespace Agentur
{
    /// How much of the PC the agents take, and the limits to it (DESIGN.md
    /// section 8), in the host. On its main thread, but for the measuring.
    ///
    /// Every two seconds while the window can be seen, every thirty while an
    /// agent runs, and otherwise not at all.
    class Resources
    {
    public:
        using Running = std::function<std::vector<Native::Gauge::Agent>()>;
        /// Those of the projects on the left side.
        using Folders = std::function<Core::Usage::Folders()>;
        Resources(winrt::Windows::System::DispatcherQueue const& dispatcher, Running running, Folders folders, std::function<void(Core::Json::Value const&)> send);
        ~Resources();

        /// The PC is short of memory, and most likely because of this project.
        std::function<void(long long project)> RunsOut;

        /// The jobs that this agent of this project is started in, the
        /// outermost first. Without a program for what is not an agent, such
        /// as a server, which stands back as builds do.
        std::vector<std::shared_ptr<Native::Job>> JobsFor(Core::Store::ProjectRecord const& project, std::wstring const& program);

        /// Those of the settings and the projects, on what already runs too.
        void Limit(std::vector<Core::Store::ProjectRecord> const& projects);

        /// Whether an agent of this project was refused memory after that
        /// time (GetTickCount64).
        bool MemoryRanOut(long long project, unsigned long long since);

        /// Somebody looks, or no longer.
        void Watch(bool on);
        /// An agent has started or ended.
        void Changed();
        /// The window is told what there is to tell without measuring.
        void Tell() { Tell({}); }

    private:
        void Measure();
        void Take(Core::Usage::Reading reading, bool watched, int round);
        void Tell(Core::Usage::Shares const& shares);
        bool Apply(Native::Job& job, Core::Store::ProjectRecord const& project);
        bool IsAgent(DWORD process);
        void Time();

        winrt::Windows::System::DispatcherQueueTimer m_timer{ nullptr };
        winrt::Windows::System::DispatcherQueue m_dispatcher{ nullptr };
        Running m_running;
        Folders m_folders;
        std::function<void(Core::Json::Value const&)> m_send;
        std::shared_ptr<Native::Job> m_all;
        std::map<long long, std::shared_ptr<Native::Job>> m_projects;

        /// The next three are for the thread that hears of the jobs too.
        std::mutex m_lock;
        std::map<long long, unsigned long long> m_ranOut;
        /// The projects whose builds and the like stand back for the user's
        /// own programs, once they have run for a while: a short command is
        /// something the agent waits for. The agents never do. On a busy PC,
        /// that made them take ten seconds to answer instead of one.
        std::set<long long> m_lowered;
        std::set<std::wstring> m_agents;
        std::unique_ptr<Native::JobNews> m_news;

        /// Windows did not accept a limit.
        bool m_refused{ false };

        bool m_watched{ false }, m_measuring{ false };
        /// Counts the times of watching: what was measured before is not for
        /// the next one.
        int m_round{ 0 };
        std::optional<Core::Usage::Reading> m_last, m_before, m_lastChecked;
        Core::Usage::Labels m_labels;
        Core::Ui::MemoryWarning m_warning;
        std::map<long long, std::wstring> m_told;
        double const m_memory{ Native::Gauge::MemoryOfPc() };

        std::shared_ptr<Native::Gauge> m_gauge{ std::make_shared<Native::Gauge>() };
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
        std::unique_ptr<Worker> m_worker;
    };
}
