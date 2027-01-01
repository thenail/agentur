#include "pch.h"
#include <fstream>
#include "Conversations.h"
#include "Link.h"
#include "Times.h"
#include "Trace.h"
#include "Native/ChildProcess.h"
#include "Native/Credentials.h"
#include "Native/Editor.h"
#include "Native/Tools.h"
#include <cwctype>
#include <winrt/Windows.Networking.Connectivity.h>

// The agents' programs on this PC (DESIGN.md section 12): where they are,
// whether they are signed in, and helping the user to get there. Agentur
// never sees how they sign in: that is between the user and the program.

namespace Agentur
{
    namespace Agents = Core::Agents;
    using Core::Json::TextOf;
    using Core::Json::Value;

    void Conversations::FindTool(std::wstring const& agent)
    {
        if (!m_recording.empty() || std::exchange(m_tools[agent].Looking, true)) return;
        std::wstring chosen;
        if (auto there = m_settings.Programs.find(agent); there != m_settings.Programs.end()) chosen = there->second;
        // Runs the tool to ask for its version, so not here.
        std::thread([this, agent, chosen, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher]
        {
            auto const& who = Agents::Of(agent);
            auto found = Native::Tools::Find(who.Program, who.Folders, chosen);
#ifdef _DEBUG
            // Only those named in this file count as installed, to see how it
            // is without any (ChatProbe.h).
            wchar_t pretended[MAX_PATH];
            if (auto length = GetEnvironmentVariableW(L"AGENTUR_AGENTS", pretended, MAX_PATH); length > 0 && length < MAX_PATH)
            {
                std::wifstream file(pretended);
                std::wstring all((std::istreambuf_iterator<wchar_t>(file)), std::istreambuf_iterator<wchar_t>());
                if (all.find(agent) == std::wstring::npos) found.reset();
            }
#endif
            Tool tool;
            tool.Known = true;
            if (found)
            {
                tool.Path = found->Path;
                tool.Version = found->Version;
                if (!who.AskSignedIn.empty())
                    if (auto told = Native::Tools::Output(found->Path, who.AskSignedIn)) tool.SignedIn = who.SignedIn(*told);
            }
            dispatcher.TryEnqueue([this, agent, alive, tool] { if (alive.lock()) OnTool(agent, tool); });
        }).detach();
    }

    void Conversations::OnTool(std::wstring const& agent, Tool const& tool)
    {
        bool fresh = m_tools[agent].Path != tool.Path || !m_tools[agent].Known;
        auto before = std::exchange(m_tools[agent], tool).SignedIn;
        // Known from its plan (OnLimits), which looking for it again does not tell.
        if (!fresh && !tool.SignedIn) m_tools[agent].SignedIn = before;
        if (fresh) Trace::Log(agent + (tool.Path.empty() ? L": not found" : L": found"));
        if (!tool.Path.empty() && m_installing.erase(agent) && !Agents::Of(agent).Free) m_new.insert(agent);
        TellAgents();
        if (fresh) LeaveMissing();
        for (auto& conversation : m_all)
            if (conversation->Is.Agent == agent && conversation->With && !conversation->Process && conversation->Generation == 0 && (fresh || !conversation->Waits.empty()))
            {
                EnsureProcess(*conversation);
                Tell(*conversation);
            }
        if (tool.Path.empty())
        {
            for (auto& conversation : m_all)
                if (conversation->Is.Agent == agent && !conversation->Waits.empty())
                {
                    conversation->Held = true;
                    conversation->Problem = L"noAgent";
                    Tell(*conversation);
                }
                // It is not starting any more, as it was said to be meanwhile.
                else if (conversation->Is.Agent == agent && conversation->Empty()) Tell(*conversation);
            return;
        }
        UpdateTools();
        if (!fresh) return;
        if (m_plansWanted) LookAtPlans();
        AskForLists();
        for (auto& conversation : m_all)
            if (conversation->Shown && conversation->Is.Agent == agent) LookInto(*conversation);
        Later();
    }

    std::wstring Conversations::Preferred(std::wstring const& agent) const
    {
        return Agents::Preferred(agent, [this](std::wstring const& id) -> std::optional<bool>
        {
            auto tool = m_tools.find(id);
            if (tool == m_tools.end() || (!tool->second.Known && tool->second.Path.empty())) return std::nullopt;
            return !tool->second.Path.empty();
        });
    }

    void Conversations::LeaveMissing()
    {
        struct Move { std::wstring Folder, Agent, Terminal; };
        std::vector<Move> moves;
        for (auto const& each : m_all)
            if (each->Empty() && !each->Is.Folder.empty())
                if (auto other = Preferred(each->Is.Agent); other != each->Who().Id) moves.push_back({ each->Is.Folder, other, each->Terminal });
        for (auto const& each : moves) New(each.Folder, each.Agent, false, each.Terminal);
    }

    namespace
    {
        /// Paid by the amount, or no connection at all: then no update, as
        /// one is some hundred megabytes. Asked again within the hour.
        bool Metered()
        {
            try
            {
                using namespace winrt::Windows::Networking::Connectivity;
                auto profile = NetworkInformation::GetInternetConnectionProfile();
                if (!profile) return true;
                auto cost = profile.GetConnectionCost();
                return cost.NetworkCostType() != NetworkCostType::Unrestricted || cost.Roaming() || cost.OverDataLimit() || cost.ApproachingDataLimit();
            }
            catch (...)
            {
                return false;
            }
        }
    }

    void Conversations::UpdateTools()
    {
        constexpr ULONGLONG Every = 12ull * 60 * 60 * 1000;
        if (!m_recording.empty() || !m_settings.UpdateAgents || Metered()) return;
        for (auto const& who : Agents::All())
        {
            auto const& tool = m_tools[who.Id];
            // Only one that updates itself; another's version is the user's to choose.
            if (tool.Path.empty() || who.Update.empty() || m_updating.contains(who.Id)) continue;
            if (auto last = m_updated.find(who.Id); last != m_updated.end() && GetTickCount64() - last->second < Every) continue;
            auto lower = tool.Path;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
            bool byWinget = lower.find(LR"(\microsoft\winget\)") != std::wstring::npos && !who.Package.empty();
            m_updated[who.Id] = GetTickCount64();
            m_updating.insert(who.Id);
            std::thread([this, id = who.Id, path = tool.Path, byWinget, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher]
            {
                auto const& who = Agents::Of(id);
                std::optional<std::string> told;
                bool off = who.UpdatesOff && who.UpdatesOff();
                if (!off && byWinget)
                {
                    wchar_t folder[MAX_PATH];
                    auto length = ExpandEnvironmentStringsW(LR"(%LOCALAPPDATA%\Microsoft\WindowsApps\winget.exe)", folder, MAX_PATH);
                    if (length > 0 && length <= MAX_PATH)
                        told = Native::Tools::Output(folder, { L"upgrade", L"--exact", L"--id", who.Package, L"--silent", L"--disable-interactivity",
                                                               L"--accept-source-agreements", L"--accept-package-agreements" }, 600);
                }
                else if (!off) told = Native::Tools::Output(path, who.Update, 600);
                dispatcher.TryEnqueue([this, id, off, told, alive]
                {
                    if (!alive.lock()) return;
                    m_updating.erase(id);
                    if (off) return Trace::Log(id + L": updates are off");
                    auto said = told ? Core::Json::FromUtf8(*told) : L"no answer";
                    while (!said.empty() && std::iswspace(said.back())) said.pop_back();
                    if (auto line = said.rfind(L'\n'); line != std::wstring::npos) said.erase(0, line + 1);
                    Trace::Log(id + L": update: " + said);
                    // Asks for its version again; the conversations it starts from now use the new one.
                    FindTool(id);
                });
            }).detach();
        }
    }

    void Conversations::TellAgents()
    {
        auto list = Value::MakeArray();
        for (auto const& agent : Agents::All())
        {
            auto const& tool = m_tools[agent.Id];
            auto each = Value::MakeObject();
            each.Set(L"id", agent.Id);
            each.Set(L"state", !tool.Path.empty() ? L"there" : tool.Known ? L"missing" : L"looking");
            each.Set(L"version", tool.Version);
            if (tool.SignedIn) each.Set(L"signedIn", *tool.SignedIn);
            each.Set(L"key", KeyOf(agent));
            if (m_new.contains(agent.Id)) each.Set(L"new", true);
            if (auto models = m_models.find(agent.Id); models != m_models.end()) each.Set(L"models", models->second);
            if (auto modes = m_modes.find(agent.Id); modes != m_modes.end()) each.Set(L"modes", modes->second);
            if (auto plan = m_plans.find(agent.Id); plan != m_plans.end()) each.Set(L"plan", plan->second.ToJson());
            list.Append(each);
        }
        auto message = Link::Make(Link::Type::AgentStates);
        message.Set(L"agents", list);
        m_send(message);
    }

    void Conversations::OnLimits(std::wstring const& agent, std::vector<Core::Usage::Limit> const& limits, bool all)
    {
        bool differs = m_plans[agent].Take(limits, Core::Time::Now(), all);
        // Only who is signed in has a plan. Some agents tell it in no other way.
        if (auto& tool = m_tools[agent]; !tool.SignedIn && !limits.empty())
        {
            tool.SignedIn = true;
            differs = true;
        }
        if (differs) TellAgents();
    }

    void Conversations::LookAtPlans()
    {
        constexpr double Between = 5 * 60 * 1000;
        if (!m_recording.empty()) return;
        for (auto const& agent : Agents::All())
        {
            auto const& tool = m_tools[agent.Id];
            // With a key, it is paid by use and has no plan.
            if (!agent.PlanQuestion || tool.Path.empty() || !tool.SignedIn.value_or(true) || !KeyOf(agent).empty()) continue;
            auto now = Core::Time::Now();
            // One at work tells by itself, but not which models have a limit.
            auto since = now - m_planAsked[agent.Id];
            if (since < Between || (since < 3 * Between && now - m_plans[agent.Id].At < Between)) continue;
            m_planAsked[agent.Id] = now;
            auto limits = std::make_shared<std::vector<Core::Usage::Limit>>();
            auto answered = std::make_shared<bool>(false);
            AskAside(agent.Id, agent.PlanQuestion(), 20,
                [limits, answered, answer = agent.PlanAnswer](std::string& heard)
                {
                    auto told = answer(heard);
                    if (told) *limits = std::move(*told);
                    return *answered = told.has_value();
                },
                [this, limits, answered, id = agent.Id, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher]
                {
                    if (limits->empty()) Trace::Log(id + L": did not say how much of the plan is used");
                    dispatcher.TryEnqueue([this, id, alive, limits, answered]
                    {
                        if (!alive.lock()) return;
                        if (!limits->empty()) return OnLimits(id, *limits, true);
                        // It may have been signed out since. No answer at all says nothing.
                        if (!*answered || !Agents::Of(id).AskSignedIn.empty() || !m_tools[id].SignedIn) return;
                        m_tools[id].SignedIn.reset();
                        TellAgents();
                    });
                });
        }
    }

    void Conversations::TellReport(std::wstring const& agent)
    {
        auto const& its = m_reports[agent];
        auto message = Link::Make(Link::Type::Report);
        message.Set(L"agent", agent);
        message.Set(L"report", its.Is.ToJson());
        message.Set(L"asking", its.Asking);
        m_send(message);
    }

    void Conversations::LookAtReport(std::wstring const& id)
    {
        constexpr double Fresh = 5 * 60 * 1000;
        auto const& agent = Agents::Of(id);
        if (agent.Id != id || !agent.ReportQuestion) return;
        auto& its = m_reports[id];
        bool known = its.Is.Told && Core::Time::Now() - its.At < Fresh;
        if (its.Asking || known || m_tools[id].Path.empty() || !m_recording.empty()) return TellReport(id);
        its.Asking = true;
        TellReport(id);

        struct Heard
        {
            Core::Usage::Report Is;
            std::vector<Core::Usage::Limit> Limits;
            bool All{ false };
        };
        auto heard = std::make_shared<Heard>();
        auto alive = std::weak_ptr(m_alive);
        AskAside(id, agent.ReportQuestion(), 120,
            [this, heard, id, alive, dispatcher = m_dispatcher, answer = agent.ReportAnswer](std::string& text)
            {
                bool who = heard->Is.Email.empty() && heard->Is.Plan.empty();
                heard->All = answer(text, heard->Is, heard->Limits);
                // Whose it is comes long before the rest. What was known of that stays meanwhile.
                if (!heard->All && who && !(heard->Is.Email.empty() && heard->Is.Plan.empty()))
                    dispatcher.TryEnqueue([this, id, alive, now = heard->Is]
                    {
                        if (!alive.lock()) return;
                        auto& its = m_reports[id].Is;
                        its.Email = now.Email;
                        its.Organization = now.Organization;
                        its.Plan = now.Plan;
                        TellReport(id);
                    });
                return heard->All;
            },
            [this, heard, id, alive, dispatcher = m_dispatcher]
            {
                if (!heard->All) Trace::Log(id + L": did not say what the limits went to");
                dispatcher.TryEnqueue([this, id, alive, heard]
                {
                    if (!alive.lock()) return;
                    auto& its = m_reports[id];
                    its.Asking = false;
                    if (heard->All)
                    {
                        its.Is = heard->Is;
                        its.At = Core::Time::Now();
                        if (!heard->Limits.empty()) OnLimits(id, heard->Limits, true);
                    }
                    TellReport(id);
                });
            });
    }

    namespace
    {
        /// What was heard, and of those known before the ones that may still
        /// come, which a list made meanwhile leaves out.
        void Merge(std::vector<Agents::Server>& known, std::vector<Agents::Server> const& heard, bool more)
        {
            auto all = heard;
            if (more)
                for (auto const& each : known)
                    if (std::none_of(heard.begin(), heard.end(), [&](auto const& one) { return one.Name == each.Name; })) all.push_back(each);
            known = std::move(all);
        }
    }

    void Conversations::TellServers(long long project, std::wstring const& agent)
    {
        auto const& its = m_servers[{ project, agent }];
        auto message = Link::Make(Link::Type::Servers);
        message.Set(L"project", static_cast<double>(project));
        message.Set(L"agent", agent);
        message.Set(L"servers", Agents::ToJson(its.All));
        message.Set(L"told", its.Told);
        message.Set(L"asking", its.Asking);
        message.Set(L"switching", its.Switching);
        message.Set(L"refused", its.Refused);
        message.Set(L"why", its.Why);
        m_send(message);
    }

    void Conversations::LookAtServers(long long project)
    {
        // Asked again when it is looked at again, but not at every click.
        constexpr double Fresh = 60 * 1000;
        for (auto const& agent : Agents::All())
        {
            if (!agent.ServersQuestion || m_tools[agent.Id].Path.empty() || !m_recording.empty()) continue;
            auto const& its = m_servers[{ project, agent.Id }];
            if (its.Asking || its.Switching || (its.Told && Core::Time::Now() - its.At < Fresh)) TellServers(project, agent.Id);
            else AskServers(project, agent.Id, {}, false);
        }
    }

    void Conversations::SwitchServer(long long project, std::wstring const& agent, std::wstring const& server, bool on)
    {
        auto const& who = Agents::Of(agent);
        auto& its = m_servers[{ project, agent }];
        if (who.Id != agent || !who.ServersQuestion || server.empty() || m_tools[agent].Path.empty() || its.Switching) return;
        auto folder = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return each.Id == project; });
        if (folder == m_projects.end()) return;
        std::wstring other;
        if (auto const& is = folder->Folder; is.size() > 1 && is[1] == L':' && std::iswalpha(is[0]))
        {
            other = is;
            other[0] = std::iswupper(is[0]) ? static_cast<wchar_t>(std::towlower(is[0])) : static_cast<wchar_t>(std::towupper(is[0]));
        }
        // What was asked before is not taken any more.
        ++its.Generation;
        its.Asking = false;
        its.Switching = true;
        its.Refused = false;
        its.Why.clear();
        // As it will be, until it is told.
        for (auto& each : its.All)
            if (each.Name == server) each.State = on ? L"pending" : L"disabled";
        TellServers(project, agent);
        // One change at a time, whatever the project: two of the agent's
        // processes that write at once lose one of the changes.
        m_switches.push_back([this, project, agent, server, on, other] { AskServers(project, agent, server, on, other); });
        if (!m_switching) NextSwitch();
    }

    void Conversations::NextSwitch()
    {
        m_switching = !m_switches.empty();
        if (!m_switching) return;
        auto next = std::move(m_switches.front());
        m_switches.pop_front();
        next();
    }

    void Conversations::AskServers(long long project, std::wstring const& agent, std::wstring const& server, bool on, std::wstring const& other)
    {
        bool change = !server.empty();
        auto folder = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return each.Id == project; });
        auto& its = m_servers[{ project, agent }];
        if (folder == m_projects.end() || m_gone.contains(folder->Folder))
        {
            if (!change) return;
            its.Switching = false;
            TellServers(project, agent);
            return NextSwitch();
        }
        auto const& who = Agents::Of(agent);
        auto generation = ++its.Generation;
        if (!change)
        {
            its.Asking = true;
            TellServers(project, agent);
        }

        struct Heard
        {
            Agents::Servers Is;
            /// What was last passed on.
            std::vector<Agents::Server> Told;
            bool Ever{ false };
            int Times{ 0 };
        };
        auto heard = std::make_shared<Heard>();
        auto alive = std::weak_ptr(m_alive);
        auto dispatcher = m_dispatcher;
        // What is heard is shown at once, though some are still starting.
        auto pass = [this, project, agent, generation, alive, dispatcher](std::vector<Agents::Server> all, bool more)
        {
            dispatcher.TryEnqueue([this, project, agent, generation, alive, all = std::move(all), more]
            {
                if (!alive.lock()) return;
                auto& its = m_servers[{ project, agent }];
                if (its.Generation != generation) return;
                Merge(its.All, all, more);
                its.Told = true;
                TellServers(project, agent);
            });
        };
        AskIn(agent, who.ServerArguments, folder->Folder, who.ServersQuestion(server, on), 30,
            [heard, pass, change, answer = who.ServersAnswer, again = who.ServersAgain](std::string& text, std::string& more)
            {
                answer(text, heard->Is);
                if (!heard->Is.Told) return false;
                heard->Ever = true;
                if (heard->Is.All != heard->Told) pass(heard->Told = heard->Is.All, heard->Is.More);
                // What it said may be from before the change.
                bool before = change && !heard->Is.Switched && heard->Is.Refused.empty();
                // A change is not kept waiting for servers that start: the
                // list is asked for again after it.
                bool starting = !change && (heard->Is.Starting || heard->Is.More);
                // About as long as a server takes to start, and a little more.
                if ((!starting && !before) || ++heard->Times >= 15) return true;
                heard->Is.Told = false;
                more = again();
                return false;
            },
            [this, heard, project, agent, server, on, other, generation, change, alive, dispatcher]
            {
                if (!heard->Ever) Trace::Log(agent + L": did not say which MCP servers there are");
                dispatcher.TryEnqueue([this, heard, project, agent, server, on, other, generation, change, alive]
                {
                    if (!alive.lock()) return;
                    auto& its = m_servers[{ project, agent }];
                    bool same = its.Generation == generation;
                    if (same)
                    {
                        its.Asking = false;
                        its.At = Core::Time::Now();
                        if (heard->Ever)
                        {
                            Merge(its.All, heard->Is.All, heard->Is.More);
                            its.Told = true;
                        }
                    }
                    if (!change)
                    {
                        if (same) TellServers(project, agent);
                        return;
                    }
                    its.Switching = false;
                    its.Refused = !heard->Is.Switched;
                    its.Why = heard->Is.Refused;
                    TellServers(project, agent);
                    // Those that wait for the user have it with their next message.
                    if (heard->Is.Switched)
                        for (auto& each : m_all)
                            if (each->Is.Project == project && each->Is.Agent == agent && each->Process && !each->Busy()) EndProcess(*each);
                    // Ready for the next, unless the folder is to be changed
                    // written the other way too, which is only changed: one
                    // that has no such server there refuses, which is as good.
                    auto after = [this, project, agent]
                    {
                        auto const& now = m_servers[{ project, agent }];
                        bool starting = std::any_of(now.All.begin(), now.All.end(), [](auto const& each) { return each.State == L"pending"; });
                        if (starting && !now.Switching && !now.Asking) AskServers(project, agent, {}, false);
                        NextSwitch();
                    };
                    if (!heard->Is.Switched || other.empty()) return after();
                    auto const& who = Agents::Of(agent);
                    auto done = std::make_shared<Agents::Servers>();
                    AskIn(agent, who.ServerArguments, other, who.ServersQuestion(server, on), 30,
                        [done, answer = who.ServersAnswer](std::string& text, std::string&)
                        {
                            answer(text, *done);
                            return done->Switched || !done->Refused.empty();
                        },
                        [alive, after, dispatcher = m_dispatcher]
                        {
                            dispatcher.TryEnqueue([alive, after] { if (alive.lock()) after(); });
                        });
                });
            });
    }

    void Conversations::AskAside(std::wstring const& agent, std::vector<std::string> lines, int seconds, std::function<bool(std::string&)> take, std::function<void()> over)
    {
        AskIn(agent, Agents::Of(agent).PlanArguments, {}, std::move(lines), seconds, [take = std::move(take)](std::string& heard, std::string&) { return take(heard); }, std::move(over));
    }

    void Conversations::AskIn(std::wstring const& agent, std::vector<std::wstring> arguments, std::wstring folder, std::vector<std::string> lines, int seconds,
                              std::function<bool(std::string&, std::string&)> take, std::function<void()> over)
    {
        if (folder.empty())
        {
            // Not a project's folder: nothing in one has to do with it.
            wchar_t temporary[MAX_PATH]{};
            GetTempPathW(MAX_PATH, temporary);
            folder = temporary;
        }
        std::thread([program = m_tools[agent].Path, arguments = std::move(arguments), folder = std::move(folder), lines = std::move(lines), seconds, take = std::move(take), over = std::move(over)]
        {
            struct Heard
            {
                std::mutex Lock;
                std::condition_variable Some;
                bool Over{ false };
                std::string Text, Again;
            } heard;
            Native::ChildProcess::Options options;
            options.Program = program;
            options.Arguments = arguments;
            options.Folder = folder;
            options.Raw = [&](std::string_view text)
            {
                std::lock_guard guard(heard.Lock);
                if (heard.Over) return;
                heard.Text += text;
                std::string again;
                bool done = take(heard.Text, again);
                if (!again.empty()) heard.Again = std::move(again);
                heard.Over = done;
                if (done || !heard.Again.empty()) heard.Some.notify_all();
            };
            options.Closed = [&]
            {
                std::lock_guard guard(heard.Lock);
                heard.Over = true;
                heard.Some.notify_all();
            };
            {
                Native::ChildProcess process(std::move(options));
                if (process.Started())
                {
                    for (auto const& line : lines) process.Write(line);
                    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
                    std::unique_lock guard(heard.Lock);
                    while (heard.Some.wait_until(guard, until, [&] { return heard.Over || !heard.Again.empty(); }) && !heard.Over)
                    {
                        auto again = std::exchange(heard.Again, {});
                        guard.unlock();
                        std::this_thread::sleep_for(std::chrono::seconds(1));
                        process.Write(again);
                        guard.lock();
                    }
                    heard.Over = true;
                    guard.unlock();
                    process.CloseInput();
                    process.Wait(2000);
                }
            }
            over();
        }).detach();
    }

    std::wstring Conversations::KeyOf(Agents::Agent const& agent) const
    {
        if (agent.KeyVariable.empty()) return {};
        if (Native::Credentials::Read(agent.Id)) return L"own";
        return GetEnvironmentVariableW(agent.KeyVariable.c_str(), nullptr, 0) > 1 ? L"windows" : L"";
    }

    void Conversations::SetUp(std::wstring const& id, std::wstring const& what)
    {
        auto const& all = Agents::All();
        auto agent = std::find_if(all.begin(), all.end(), [&](auto const& each) { return each.Id == id; });
        if (agent == all.end()) return;
        wchar_t place[MAX_PATH]{};
        if (what == L"install")
        {
            // Agentur goes on by itself when it is there. The user may have
            // closed the terminal, so not for ever.
            m_installing[id] = GetTickCount64() + 15ull * 60 * 1000;
            if (!m_looks)
            {
                m_looks = m_dispatcher.CreateTimer();
                m_looks.Interval(std::chrono::seconds(3));
                m_looks.Tick([this, alive = std::weak_ptr(m_alive)](auto&&, auto&&)
                {
                    if (!alive.lock()) return;
                    std::erase_if(m_installing, [](auto const& each) { return GetTickCount64() > each.second; });
                    if (m_installing.empty()) return m_looks.Stop();
                    for (auto const& [agent, until] : m_installing) FindTool(agent);
                });
            }
            m_looks.Start();
#ifdef _DEBUG
            if (GetEnvironmentVariableW(L"AGENTUR_AGENTS", nullptr, 0)) return;
#endif
            ExpandEnvironmentStringsW(LR"(%SystemRoot%\System32\cmd.exe)", place, MAX_PATH);
            wchar_t home[MAX_PATH]{};
            ExpandEnvironmentStringsW(L"%USERPROFILE%", home, MAX_PATH);
            // It stays open, so that what winget says can be read.
            Native::Editor::InTerminal(place, { L"/k", L"winget", L"install", L"--exact", L"--id", agent->Package }, home);
        }
        else if (what == L"signIn")
        {
            auto const& tool = m_tools[id];
            if (m_new.erase(id)) TellAgents();
            ExpandEnvironmentStringsW(L"%USERPROFILE%", place, MAX_PATH);
            if (!tool.Path.empty()) Native::Editor::InTerminal(tool.Path, agent->SignIn, place);
        }
        else if (what == L"key")
        {
            // A process has the key it was started with. Those at work are
            // let be, and have the new one the next time.
            for (auto& each : m_all)
                if (each->Is.Agent == id && each->Process && !each->Busy()) EndProcess(*each);
            TellAgents();
        }
    }
}
