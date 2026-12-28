#include "pch.h"
#include "Conversations.h"
#include "Link.h"
#include "Times.h"
#include "Trace.h"
#include "Native/ChildProcess.h"
#include "Native/Credentials.h"
#include "Native/Editor.h"
#include "Native/Tools.h"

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
        TellAgents();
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
            return;
        }
        if (!fresh) return;
        if (m_plansWanted) LookAtPlans();
        AskForLists();
        for (auto& conversation : m_all)
            if (conversation->Shown && conversation->Is.Agent == agent) LookInto(*conversation);
        Later();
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
            if (auto models = m_models.find(agent.Id); models != m_models.end()) each.Set(L"models", models->second);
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

    void Conversations::AskAside(std::wstring const& agent, std::vector<std::string> lines, int seconds, std::function<bool(std::string&)> take, std::function<void()> over)
    {
        std::thread([program = m_tools[agent].Path, arguments = Agents::Of(agent).PlanArguments, lines = std::move(lines), seconds, take = std::move(take), over = std::move(over)]
        {
            struct Heard
            {
                std::mutex Lock;
                std::condition_variable Some;
                bool Over{ false };
                std::string Text;
            } heard;
            Native::ChildProcess::Options options;
            options.Program = program;
            options.Arguments = arguments;
            // Not a project's folder: nothing in one has to do with it.
            wchar_t folder[MAX_PATH]{};
            GetTempPathW(MAX_PATH, folder);
            options.Folder = folder;
            options.Raw = [&](std::string_view text)
            {
                std::lock_guard guard(heard.Lock);
                if (heard.Over) return;
                heard.Text += text;
                if (!take(heard.Text)) return;
                heard.Over = true;
                heard.Some.notify_all();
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
                    std::unique_lock guard(heard.Lock);
                    heard.Some.wait_for(guard, std::chrono::seconds(seconds), [&] { return heard.Over; });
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
            ExpandEnvironmentStringsW(LR"(%SystemRoot%\System32\cmd.exe)", place, MAX_PATH);
            wchar_t home[MAX_PATH]{};
            ExpandEnvironmentStringsW(L"%USERPROFILE%", home, MAX_PATH);
            // It stays open, so that what winget says can be read.
            Native::Editor::InTerminal(place, { L"/k", L"winget", L"install", L"--exact", L"--id", agent->Package }, home);
        }
        else if (what == L"signIn")
        {
            auto const& tool = m_tools[id];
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
