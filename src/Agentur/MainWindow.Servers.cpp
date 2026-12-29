#include "pch.h"
#include "MainWindow.xaml.h"
#include "Chat/Words.h"
#include "Link.h"
#include "Native/Editor.h"
#include "Serve/Serve.h"
#include "Strings.h"

// A project's servers (DESIGN.md section 8, "Servers"): the page of one, with
// what it writes, and the list of them under the project's Settings. The host
// runs them; the window only shows them and asks.

using namespace winrt;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Chat = ::Agentur::Core::Chat;
namespace Link = ::Agentur::Link;
namespace Serve = ::Agentur::Core::Serve;
namespace Strings = ::Agentur::Strings;

namespace winrt::Agentur::implementation
{
    Value const* MainWindow::ServerStatus(std::wstring const& id) const
    {
        if (!m_services || id.empty()) return nullptr;
        for (auto const& each : m_services->DevServers)
            if (TextOf(each, L"id") == id) return &each;
        return nullptr;
    }

    void MainWindow::ShowServer(std::wstring const& id)
    {
        if (!ServerStatus(id)) return;
        if (m_page == Shown::Server && m_server == id) return DrawServer();
        m_server = id;
        ShowPage(Shown::Server);
        Select();
    }

    void MainWindow::DrawServer()
    {
        if (!m_list || m_page != Shown::Server) return;
        auto status = ServerStatus(m_server);
        if (!status) return;
        auto state = TextOf(*status, L"state"), url = TextOf(*status, L"url"), problem = TextOf(*status, L"problem");
        bool running = state == L"running";
        auto buttons = Value::MakeArray();
        auto button = [&](wchar_t const* key, wchar_t const* text)
        {
            auto one = Value::MakeObject();
            one.Set(L"key", key);
            one.Set(L"text", Strings::Get(text));
            buttons.Append(one);
        };
        if (running)
        {
            button(L"stop", L"ServerStop");
            button(L"restart", L"ServerRestart");
            if (!url.empty()) button(L"open", L"ServerOpen");
        }
        else button(L"start", L"ServerStart");
        button(L"settings", L"ServerEdit");

        std::wstring line;
        if (running) line = Strings::Get(L"ServerRunning") + (url.empty() ? L"" : L" \x00B7 " + url);
        else if (problem == L"folder") line = Strings::Get(L"ServerNoFolder");
        else if (problem == L"start") line = Strings::Get(L"ServerNoStart");
        else if (state == L"failed")
        {
            auto code = status->Find(L"code");
            auto number = code ? static_cast<long long>(code->AsNumber().value_or(0)) : 0;
            line = number ? Strings::Format(L"ServerFailedCode", { std::to_wstring(number) }) : Strings::Get(L"ServerFailed");
        }
        else line = Strings::Get(state == L"ended" ? L"ServerEnded" : L"ServerStopped");

        auto server = Value::MakeObject();
        server.Set(L"id", m_server);
        server.Set(L"state", line);
        server.Set(L"good", running);
        server.Set(L"bad", state == L"failed");
        server.Set(L"command", TextOf(*status, L"command"));
        if (auto other = TextOf(*status, L"running"); !other.empty()) server.Set(L"other", Strings::Format(L"ServerRunsOther", { other }));
        server.Set(L"buttons", buttons);
        if (running)
        {
            auto input = Value::MakeObject();
            input.Set(L"hint", Strings::Get(L"ServerInputHint"));
            input.Set(L"label", Strings::Get(L"ServerInput"));
            input.Set(L"most", static_cast<double>(Serve::MostLine));
            server.Set(L"input", input);
        }
        server.Set(L"empty", Strings::Get(running ? L"ServerNothing" : L"ServerNotRunning"));
        server.Set(L"label", Strings::Get(L"ServerOutput"));
        auto view = Value::MakeObject();
        view.Set(L"server", server);
        m_list->Show(Chat::Visible(TextOf(*status, L"name")), view);
    }

    void MainWindow::DoServer(std::wstring const& what, std::wstring const& id)
    {
        auto status = ServerStatus(id);
        if (!status) return;
        // A line typed under its output: "input\n" and the line.
        if (what.starts_with(L"input\n"))
        {
            Ask(Link::Type::ServerInput, { { L"id", id }, { L"text", what.substr(6) } });
            return;
        }
        if (what == L"open") return (void)::Agentur::Native::Editor::OpenLink(TextOf(*status, L"url"));
        if (what == L"settings")
        {
            auto project = status->Find(L"project");
            ShowTokens({}, project ? static_cast<long long>(project->AsNumber().value_or(0)) : 0);
            return ShowProjectTab(ProjectTab::Settings);
        }
        wchar_t const* type = what == L"start" ? Link::Type::StartServer : what == L"stop" ? Link::Type::StopServer : what == L"restart" ? Link::Type::RestartServer : nullptr;
        if (type) Ask(type, { { L"id", id } });
    }

    Value MainWindow::RunsOf(::Agentur::Core::Ui::Project const& project) const
    {
        auto runs = Value::MakeObject();
        runs.Set(L"name", Strings::Get(L"RunsTitle"));
        auto rows = Value::MakeArray();
        for (auto const& each : project.Servers)
        {
            auto row = Value::MakeObject();
            row.Set(L"key", L"runs remove " + each.Name);
            row.Set(L"name", each.Name);
            row.Set(L"about", each.Command);
            rows.Append(row);
        }
        runs.Set(L"rows", rows);
        if (project.Servers.empty()) runs.Set(L"none", Strings::Get(L"RunsNone"));
        runs.Set(L"remove", Strings::Get(L"ReadsFoldersRemove"));
        if (project.Servers.size() < Serve::Most && !project.Gone)
        {
            auto suggested = Value::MakeArray();
            auto found = Serve::Suggest(project.Folder, project.Servers);
            for (size_t i = 0; i < found.size(); ++i)
            {
                auto one = Value::MakeObject();
                one.Set(L"key", L"runs add " + std::to_wstring(i));
                one.Set(L"text", Strings::Format(L"RunsAddSuggested", { found[i].Command }));
                suggested.Append(one);
            }
            runs.Set(L"suggested", suggested);
            runs.Set(L"nameText", Strings::Get(L"RunsName"));
            runs.Set(L"nameHint", Strings::Get(L"RunsNameHint"));
            runs.Set(L"commandText", Strings::Get(L"RunsCommand"));
            runs.Set(L"commandHint", Strings::Get(L"RunsCommandHint"));
            runs.Set(L"add", Strings::Get(L"RunsAdd"));
            runs.Set(L"mostName", static_cast<double>(Serve::MostName));
            runs.Set(L"mostCommand", static_cast<double>(Serve::MostCommand));
        }
        else if (!project.Gone) runs.Set(L"full", Strings::Format(L"RunsMost", { std::to_wstring(Serve::Most) }));
        runs.Set(L"note", Strings::Get(L"RunsNote"));
        return runs;
    }

    void MainWindow::SetRuns(std::wstring const& what)
    {
        auto project = std::find_if(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == m_tokensProject; });
        if (project == m_services->Projects.end()) return;
        auto servers = project->Servers;
        constexpr std::wstring_view remove = L"runs remove ", add = L"runs add ", made = L"runs new ";
        if (what.starts_with(remove))
        {
            auto name = what.substr(remove.size());
            std::erase_if(servers, [&](auto const& each) { return each.Name == name; });
        }
        else if (what.starts_with(add))
        {
            auto found = Serve::Suggest(project->Folder, servers);
            auto n = static_cast<size_t>(_wtoi(what.c_str() + add.size()));
            if (n >= found.size()) return;
            found[n].Name = Serve::FreeName(servers, found[n].Name);
            servers.push_back(found[n]);
        }
        else if (what.starts_with(made))
        {
            auto rest = what.substr(made.size());
            auto split = rest.find(L'\n');
            if (split == std::wstring::npos) return;
            auto command = rest.substr(split + 1);
            if (command.find_first_not_of(L" \t") == std::wstring::npos) return;
            servers.push_back({ Serve::FreeName(servers, rest.substr(0, split)), command });
        }
        else return;
        if (servers.size() > Serve::Most) return;
        // As it will be, until the host has said so.
        auto all = Serve::ToJson(servers);
        project->Servers = Serve::FromJson(&all);
        DrawProjectSettings();
        Ask(Link::Type::SetServers, { { L"project", static_cast<double>(project->Id) }, { L"servers", all } });
    }
}
