#include "pch.h"
#include "Conversations.h"
#include "Link.h"
#include "Trace.h"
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
        m_tools[agent] = tool;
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
            list.Append(each);
        }
        auto message = Link::Make(Link::Type::AgentStates);
        message.Set(L"agents", list);
        m_send(message);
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
