#include "pch.h"
#include "Resources.h"
#include "Link.h"
#include <filesystem>
#include "Trace.h"

namespace Agentur
{
    namespace
    {
        constexpr auto Watching = std::chrono::seconds(2), Otherwise = std::chrono::seconds(30);
        /// A little less than Otherwise, which the timer may come before. While
        /// the window can be seen, a label comes and goes in 8 to 16 seconds.
        constexpr double BetweenChecks = 28, BetweenChecksWatched = 8;
        constexpr unsigned long long Giga = 1ull << 30;
    }

    Resources::Resources(winrt::Windows::System::DispatcherQueue const& dispatcher, Running running, Folders folders, std::function<void(Core::Json::Value const&)> send)
        : m_dispatcher(dispatcher), m_running(std::move(running)), m_folders(std::move(folders)), m_send(std::move(send)), m_all(std::make_shared<Native::Job>()), m_worker(std::make_unique<Worker>())
    {
        m_news = std::make_unique<Native::JobNews>(Native::JobNews::Events{
            [this](ULONG_PTR project, DWORD process)
            {
                {
                    std::lock_guard guard(m_lock);
                    if (!m_lowered.contains(static_cast<long long>(project))) return;
                }
                if (!IsAgent(process)) Native::Lower(process, true);
            },
            [this](ULONG_PTR project)
            {
                std::lock_guard guard(m_lock);
                m_ranOut[static_cast<long long>(project)] = GetTickCount64();
            } });
        m_timer = m_dispatcher.CreateTimer();
        m_timer.Tick([this](auto&&, auto&&) { Measure(); });
    }

    Resources::~Resources()
    {
        m_alive.reset();
        m_timer.Stop();
    }

    // ---------------------------------------------------------------- limits

    std::vector<std::shared_ptr<Native::Job>> Resources::JobsFor(Core::Store::ProjectRecord const& project, std::wstring const& program)
    {
        // As Windows will name it: it may be found through a link.
        std::error_code none;
        auto real = program.empty() ? std::filesystem::path() : std::filesystem::canonical(program, none);
        if (!program.empty())
        {
            std::lock_guard guard(m_lock);
            m_agents.insert(none ? program : real.wstring());
        }
        auto& job = m_projects[project.Id];
        if (!job)
        {
            job = std::make_shared<Native::Job>();
            if (!m_news->Follow(*job, static_cast<ULONG_PTR>(project.Id))) Trace::Log(L"resources: nothing will be heard of a job");
            if (!Apply(*job, project)) m_refused = true;
        }
        return { m_all, job };
    }

    bool Resources::IsAgent(DWORD process)
    {
        auto program = Native::ProgramOf(process);
        std::lock_guard guard(m_lock);
        return std::any_of(m_agents.begin(), m_agents.end(), [&](auto const& each) { return _wcsicmp(each.c_str(), program.c_str()) == 0; });
    }

    bool Resources::Apply(Native::Job& job, Core::Store::ProjectRecord const& project)
    {
        bool lower = !project.FullSpeed, was = false;
        {
            std::lock_guard guard(m_lock);
            was = lower ? !m_lowered.insert(project.Id).second : m_lowered.erase(project.Id) == 0;
        }
        if (!was)
            for (auto process : job.Processes())
                if (!IsAgent(process)) Native::Lower(process, lower);
        bool ok = job.LimitCpu(project.CpuLimit * 100);
        return job.LimitMemory(project.MemoryLimit * Giga) && ok;
    }

    void Resources::Limit(std::vector<Core::Store::ProjectRecord> const& projects)
    {
        bool ok = true;
        for (auto const& project : projects)
            if (auto job = m_projects.find(project.Id); job != m_projects.end()) ok = Apply(*job->second, project) && ok;
        if (!ok) Trace::Log(L"limits: refused (" + std::to_wstring(GetLastError()) + L")");
        if (std::exchange(m_refused, !ok) != !ok) Tell({});
    }

    bool Resources::MemoryRanOut(long long project, unsigned long long since)
    {
        std::lock_guard guard(m_lock);
        auto when = m_ranOut.find(project);
        return when != m_ranOut.end() && when->second > since;
    }

    // ------------------------------------------------------------- measuring

    void Resources::Watch(bool on)
    {
        if (std::exchange(m_watched, on) == on) return;
        ++m_round;
        if (on) Measure();
        Time();
    }

    void Resources::Changed()
    {
        if (m_running().empty())
        {
            m_labels.Clear();
            m_lastChecked.reset();
            if (!m_watched)
            {
                m_last.reset();
                m_before.reset();
            }
            if (!m_told.empty() && !m_watched) Tell({});
        }
        if (m_watched) Measure();
        Time();
    }

    void Resources::Time()
    {
        if (!m_watched && m_running().empty()) return m_timer.Stop();
        auto wait = std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(m_watched ? Watching : Otherwise);
        if (m_timer.IsRunning() && m_timer.Interval() == wait) return;
        m_timer.Interval(wait);
        m_timer.Start();
    }

    void Resources::Measure()
    {
        // One that takes long is not followed by another.
        if (std::exchange(m_measuring, true)) return;
        m_worker->Post([this, agents = m_running(), folders = m_folders(), watched = m_watched, round = m_round, gauge = m_gauge, all = m_all, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher]
        {
            auto began = GetTickCount64();
            auto reading = gauge->Read(agents, *all, watched, folders);
            if (auto took = GetTickCount64() - began; took > 200) Trace::Log(L"resources: " + std::to_wstring(took) + L" ms to read");
            dispatcher.TryEnqueue([this, alive, reading = std::move(reading), watched, round]() mutable { if (alive.lock()) Take(std::move(reading), watched, round); });
        });
    }

    void Resources::Take(Core::Usage::Reading reading, bool watched, int round)
    {
        m_measuring = false;
        if (round != m_round && m_watched)
        {
            // It was not the one that is waited for.
            Measure();
            return;
        }
        // Too short a time says nothing: then since the one before.
        bool soon = m_last && reading.At - m_last->At < 0.5;
        auto const& since = soon ? m_before : m_last;
        auto shares = Core::Usage::Between(since ? &*since : nullptr, reading);
        MEMORYSTATUSEX pc{ sizeof(pc) };
        if (GlobalMemoryStatusEx(&pc))
            if (auto project = m_warning.Check(pc.dwMemoryLoad / 100.0, shares.Projects, m_memory); project && RunsOut) RunsOut(*project);
        if (!m_lastChecked) m_lastChecked = reading;
        else if (reading.At - m_lastChecked->At >= (watched ? BetweenChecksWatched : BetweenChecks))
        {
            m_labels.Check(Core::Usage::Between(&*m_lastChecked, reading), m_memory);
            m_lastChecked = reading;
        }
        // The figures as the rings at the top have them.
        m_labels.Refresh(shares, m_memory);
        auto labels = m_labels.Text();
        if (!soon)
        {
            m_before = std::move(m_last);
            m_last = std::move(reading);
        }
        // The left side only wants to know of the labels.
        if (watched || labels != m_told) Tell(watched ? shares : Core::Usage::Shares{});
    }

    void Resources::Tell(Core::Usage::Shares const& shares)
    {
        m_told = m_labels.Text();
        auto message = Link::Make(Link::Type::Usage);
        // Without them, the window keeps those that it has.
        if (m_watched && shares.Own) message.Set(L"shares", shares.ToJson());
        auto labels = Core::Json::Value::MakeArray();
        for (auto const& [project, text] : m_told)
        {
            auto each = Core::Json::Value::MakeObject();
            each.Set(L"project", static_cast<double>(project));
            each.Set(L"text", text);
            labels.Append(each);
        }
        message.Set(L"labels", labels);
        message.Set(L"refused", m_refused);
        m_send(message);
    }
}
