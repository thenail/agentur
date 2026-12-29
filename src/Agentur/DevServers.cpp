#include "pch.h"
#include "DevServers.h"
#include <filesystem>
#include "Link.h"
#include "Settings.h"
#include "Strings.h"
#include "Trace.h"

namespace Agentur
{
    namespace Serve = Core::Serve;
    using Core::Json::TextOf;
    using Core::Json::Value;

    namespace
    {
        /// The window has what it shows of the output so often, and the files
        /// for the agents' tools less often.
        constexpr auto Every = std::chrono::milliseconds(250);
        constexpr ULONGLONG LogEvery = 2000;
        /// What the agents' tools can read of each.
        constexpr size_t LoggedLines = 400;

        std::wstring Data() { return Core::AppSettings::DefaultDirectory(); }

        std::wstring Program()
        {
            wchar_t system[MAX_PATH]{};
            GetSystemDirectoryW(system, MAX_PATH);
            return std::wstring(system) + L"\\cmd.exe";
        }

        bool IsFolder(std::wstring const& path)
        {
            auto is = GetFileAttributesW(path.c_str());
            return is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY);
        }

        /// A name for its file: the id with only what a file name may have.
        std::wstring FileOf(std::wstring const& id)
        {
            std::wstring name;
            for (auto c : id) name.push_back(iswalnum(c) || c == L'-' || c == L'_' ? c : L'-');
            return Serve::LogFolder(Data()) + L"\\" + name + L".txt";
        }

        bool SameFolder(std::wstring a, std::wstring b)
        {
            auto plain = [](std::wstring& text)
            {
                for (auto& c : text) c = c == L'/' ? L'\\' : static_cast<wchar_t>(towlower(c));
                while (text.size() > 3 && text.back() == L'\\') text.pop_back();
            };
            plain(a);
            plain(b);
            return a == b;
        }
    }

    DevServers::DevServers(winrt::Windows::System::DispatcherQueue const& dispatcher, Jobs jobs, std::function<void(Value const&)> send)
        : m_dispatcher(dispatcher), m_jobs(std::move(jobs)), m_send(std::move(send))
    {
        m_timer = m_dispatcher.CreateTimer();
        m_timer.Interval(Every);
        m_timer.Tick([this](auto&&, auto&&)
        {
            if (auto watched = Find(m_watched); watched && watched->Output.Changes() != watched->Sent) SendOutput(*watched, false);
            WriteLogs(false);
            bool running = std::any_of(m_all.begin(), m_all.end(), [](auto const& each) { return each->Process != nullptr; });
            bool unlogged = std::any_of(m_all.begin(), m_all.end(), [](auto const& each) { return each->Output.Changes() != each->Logged; });
            if (!running && !unlogged) m_timer.Stop();
        });
        // What an Agentur before this one left is no longer true.
        std::error_code none;
        std::filesystem::remove_all(Serve::LogFolder(Data()), none);
        std::filesystem::remove_all(Serve::RequestPath(Data()), none);
    }

    DevServers::~DevServers()
    {
        m_alive.reset();
        m_timer.Stop();
        for (auto& each : m_all) each->Process.reset();
        std::error_code none;
        std::filesystem::remove(Serve::StatePath(Data()), none);
        std::filesystem::remove_all(Serve::LogFolder(Data()), none);
    }

    DevServers::Server* DevServers::Find(std::wstring const& id)
    {
        for (auto& each : m_all)
            if (each->Id == id) return each.get();
        return nullptr;
    }

    void DevServers::Projects(std::vector<Core::Store::ProjectRecord> const& projects, std::set<std::wstring> const& gone)
    {
        m_projects = projects;
        std::vector<std::unique_ptr<Server>> now;
        bool changed = false;
        for (auto const& project : projects)
        {
            if (project.Hidden) continue;
            for (auto const& each : project.Servers)
            {
                auto id = Serve::IdOf(project.Id, each.Name);
                auto old = std::find_if(m_all.begin(), m_all.end(), [&](auto const& one) { return one && one->Id == id; });
                std::unique_ptr<Server> server;
                if (old != m_all.end()) server = std::move(*old);
                else
                {
                    server = std::make_unique<Server>();
                    server->Id = id;
                    changed = true;
                }
                server->Project = project.Id;
                server->Folder = project.Folder;
                changed = changed || !(server->Is == each);
                server->Is = each;
                if (gone.contains(project.Folder) && !server->Process) server->Problem = L"folder";
                now.push_back(std::move(server));
            }
        }
        // Those that are no longer there end.
        for (auto& each : m_all)
            if (each)
            {
                if (each->Process) Trace::Log(L"servers: " + each->Id + L" ended, it is gone");
                changed = true;
            }
        m_all = std::move(now);
        if (changed) TellAll();
    }

    Value DevServers::Status(std::wstring const& id) const
    {
        auto status = Value::MakeObject();
        for (auto const& each : m_all)
        {
            if (each->Id != id) continue;
            status.Set(L"id", each->Id);
            status.Set(L"project", static_cast<double>(each->Project));
            status.Set(L"name", each->Is.Name);
            status.Set(L"command", each->Is.Command);
            // What it runs, when the command has changed since it started.
            if (each->Process && each->Running != each->Is.Command) status.Set(L"running", each->Running);
            status.Set(L"state", each->State);
            status.Set(L"code", static_cast<double>(each->Code));
            status.Set(L"problem", each->Problem);
            status.Set(L"url", each->Output.Url());
        }
        return status;
    }

    void DevServers::TellAll()
    {
        auto all = Value::MakeArray();
        for (auto const& each : m_all) all.Append(Status(each->Id));
        auto message = Link::Make(Link::Type::DevServers);
        message.Set(L"servers", all);
        m_send(message);
        WriteState();
    }

    void DevServers::Tell(Server const&) { TellAll(); }

    void DevServers::NobodyLooks() { m_watched.clear(); }

    bool DevServers::Take(std::wstring const& type, Value const& message)
    {
        using namespace Link::Type;
        if (type != StartServer && type != StopServer && type != RestartServer && type != WatchServer && type != ServerInput) return false;
        auto id = TextOf(message, L"id");
        if (type == WatchServer)
        {
            m_watched = id;
            if (auto server = Find(id)) SendOutput(*server, true);
            return true;
        }
        auto server = Find(id);
        if (!server) return true;
        if (type == ServerInput)
        {
            // As a console sends it, with the line ending of Windows.
            auto text = TextOf(message, L"text").substr(0, Core::Serve::MostLine);
            if (server->Process && server->State == L"running" && server->Process->Write(Core::Json::ToUtf8(text) + "\r"))
            {
                server->Output.Typed(text);
                Soon();
            }
            return true;
        }
        if (type == StopServer) Stop(*server);
        else
        {
            if (type == RestartServer || !server->Process) Start(*server);
        }
        return true;
    }

    void DevServers::Start(Server& server)
    {
        if (server.Process) Stop(server);
        ++server.Generation;
        server.Output.Clear();
        server.Sent = 0;
        server.Code = 0;
        server.Problem.clear();
        server.Stopping = false;
        server.Running = server.Is.Command;
        auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return each.Id == server.Project; });
        if (project == m_projects.end() || !IsFolder(server.Folder))
        {
            server.State = L"failed";
            server.Problem = L"folder";
            Trace::Log(L"servers: " + server.Id + L" has no folder");
            Tell(server);
            if (server.Id == m_watched) SendOutput(server, true);
            return;
        }

        Native::ChildProcess::Options options;
        options.Program = Program();
        // As cmd.exe /c runs what is typed after it: /s keeps the quotes in it.
        options.Command = L"/d /s /c \"" + server.Is.Command + L"\"";
        options.Folder = server.Folder;
        // Through pipes nothing knows that it would be seen, and most leave out
        // their colours.
        options.Environment = { { L"FORCE_COLOR", L"1" } };
        options.Within = m_jobs(*project);
        options.ErrorsAsOutput = true;
        auto alive = std::weak_ptr(m_alive);
        auto dispatcher = m_dispatcher;
        auto id = server.Id;
        int generation = server.Generation;
        options.Raw = [this, alive, dispatcher, id, generation](std::string_view bytes)
        {
            dispatcher.TryEnqueue([this, alive, id, generation, bytes = std::string(bytes)]
            {
                if (!alive.lock()) return;
                auto server = Find(id);
                if (!server || server->Generation != generation) return;
                auto url = server->Output.Url();
                server->Output.Feed(bytes);
                if (server->Output.Url() != url) Tell(*server);
                Soon();
            });
        };
        options.Closed = [this, alive, dispatcher, id, generation]
        {
            dispatcher.TryEnqueue([this, alive, id, generation] { if (alive.lock()) OnClosed(id, generation); });
        };
        server.Process = std::make_unique<Native::ChildProcess>(std::move(options));
        if (!server.Process->Started())
        {
            Trace::Log(L"servers: " + server.Id + L" could not start, " + std::to_wstring(server.Process->Error()));
            server.Process.reset();
            server.State = L"failed";
            server.Problem = L"start";
        }
        else
        {
            Trace::Log(L"servers: " + server.Id + L" started");
            server.State = L"running";
        }
        Tell(server);
        if (server.Id == m_watched) SendOutput(server, true);
        Soon();
    }

    void DevServers::Stop(Server& server)
    {
        if (!server.Process) return;
        Trace::Log(L"servers: " + server.Id + L" stopped");
        // Its last words are not for what comes next.
        ++server.Generation;
        // With all that it started.
        server.Process.reset();
        server.State = L"stopped";
        server.Code = 0;
        Tell(server);
        Soon();
    }

    void DevServers::OnClosed(std::wstring const& id, int generation)
    {
        auto server = Find(id);
        if (!server || server->Generation != generation || !server->Process) return;
        auto code = server->Process->Wait(2000);
        server->Process.reset();
        server->Code = code ? static_cast<long long>(static_cast<int>(*code)) : 0;
        server->State = code && *code == 0 ? L"ended" : L"failed";
        Trace::Log(L"servers: " + id + L" ended by itself, " + std::to_wstring(server->Code));
        Tell(*server);
        Soon();
    }

    void DevServers::SendOutput(Server& server, bool whole)
    {
        auto from = whole ? server.Output.First() : server.SentFrom;
        auto lines = Value::MakeArray();
        for (auto const& line : server.Output.From(from)) lines.Append(line.ToJson());
        auto message = Link::Make(Link::Type::ServerOutput);
        message.Set(L"id", server.Id);
        message.Set(L"first", static_cast<double>((std::max)(from, server.Output.First())));
        message.Set(L"lines", lines);
        message.Set(L"whole", whole);
        m_send(message);
        server.Sent = server.Output.Changes();
        server.SentFrom = server.Output.Ended();
    }

    void DevServers::Soon()
    {
        if (!m_timer.IsRunning()) m_timer.Start();
    }

    void DevServers::WriteState()
    {
        std::vector<Serve::Told> all;
        for (auto const& each : m_all)
            all.push_back({ each->Folder, each->Is.Name, each->Is.Command, each->State, each->Output.Url(), each->Code, each->Generation, FileOf(each->Id) });
        auto text = all.empty() ? std::string() : Serve::Write(all);
        if (text == m_stateText) return;
        auto path = Serve::StatePath(Data());
        bool written = text.empty() ? (DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) : Serve::PutFile(path, text);
        // Tried again with the next change.
        if (written) m_stateText = text;
        WriteLogs(true);
    }

    void DevServers::WriteLogs(bool now)
    {
        if (!now && GetTickCount64() - m_loggedAt < LogEvery) return;
        m_loggedAt = GetTickCount64();
        bool made = false;
        for (auto& each : m_all)
        {
            if (each->Output.Changes() == each->Logged) continue;
            if (!std::exchange(made, true))
            {
                std::error_code none;
                std::filesystem::create_directories(Serve::LogFolder(Data()), none);
            }
            if (Serve::PutFile(FileOf(each->Id), Core::Json::ToUtf8(each->Output.Text(LoggedLines)))) each->Logged = each->Output.Changes();
        }
    }

    void DevServers::Poll()
    {
        auto asked = Serve::Take(Serve::RequestPath(Data()));
        std::vector<std::pair<long long, Serve::Server>> added;
        for (auto const& request : asked)
        {
            if (request.What == L"add")
            {
                // As the Settings page would take it, for the project of that folder.
                auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return !each.Hidden && SameFolder(each.Folder, request.Folder); });
                auto json = Serve::ToJson({ { request.Name, request.Command } });
                auto tidy = Serve::FromJson(&json);
                if (project == m_projects.end() || tidy.size() != 1 || project->Servers.size() >= Serve::Most ||
                    std::any_of(project->Servers.begin(), project->Servers.end(), [&](auto const& each) { return _wcsicmp(each.Name.c_str(), tidy[0].Name.c_str()) == 0; }))
                {
                    Trace::Log(L"servers: an agent's new one was not taken");
                    continue;
                }
                Trace::Log(L"servers: an agent added " + Serve::IdOf(project->Id, tidy[0].Name));
                added.push_back({ project->Id, tidy[0] });
                continue;
            }
            auto server = std::find_if(m_all.begin(), m_all.end(), [&](auto const& each)
            {
                return SameFolder(each->Folder, request.Folder) && _wcsicmp(each->Is.Name.c_str(), request.Name.c_str()) == 0;
            });
            if (server == m_all.end())
            {
                Trace::Log(L"servers: an agent asked for one that is not there");
                continue;
            }
            Trace::Log(L"servers: an agent asked to " + request.What + L" " + (*server)->Id);
            if (request.What == L"stop") Stop(**server);
            else if (request.What == L"restart" || !(*server)->Process) Start(**server);
        }
        // Last, as the projects are told again, and these made anew.
        for (auto const& [project, server] : added)
            if (Added) Added(project, server);
    }

    std::vector<std::wstring> DevServers::WouldEnd() const
    {
        std::vector<std::wstring> all;
        for (auto const& each : m_all)
            if (each->Process)
                all.push_back(Strings::Format(L"ServerQuit", { each->Is.Name, std::filesystem::path(each->Folder).filename().wstring() }));
        return all;
    }
}
