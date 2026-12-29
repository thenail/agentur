#pragma once

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <winrt/Windows.System.h>
#include "Json.h"
#include "Native/ChildProcess.h"
#include "Serve/Serve.h"
#include "Store/Store.h"

namespace Agentur
{
    /// The projects' servers (DESIGN.md section 8, "Servers"), in the host,
    /// which owns them as it owns the agents: they go on while the window is
    /// closed, and end with Agentur. On the host's main thread; what they
    /// write is handed over to it.
    class DevServers
    {
    public:
        using Jobs = std::function<std::vector<std::shared_ptr<Native::Job>>(Core::Store::ProjectRecord const& project)>;
        /// send: a message to the window, when there is one.
        DevServers(winrt::Windows::System::DispatcherQueue const& dispatcher, Jobs jobs, std::function<void(Core::Json::Value const&)> send);
        ~DevServers();

        /// What the projects have now. One that is gone ends; one whose command
        /// has changed goes on with the old one until it is started again.
        void Projects(std::vector<Core::Store::ProjectRecord> const& projects, std::set<std::wstring> const& gone);

        /// The window's messages that are about servers; false when this is
        /// another.
        bool Take(std::wstring const& type, Core::Json::Value const& message);
        /// All of them, for a window just opened.
        void TellAll();
        void NobodyLooks();

        /// What the agents' tools have asked for. Called every second while an
        /// agent runs.
        void Poll();
        /// One that an agent has added, with the user's leave (its tool add_server
        /// asks, as a command does), for the project to keep.
        std::function<void(long long project, Core::Serve::Server const& server)> Added;

        /// A line for each that runs, for the question before quitting.
        std::vector<std::wstring> WouldEnd() const;

        /// What the window is told of one (MainModel::SetServers).
        Core::Json::Value Status(std::wstring const& id) const;

    private:
        struct Server
        {
            std::wstring Id;
            long long Project{ 0 };
            std::wstring Folder;
            Core::Serve::Server Is;
            /// The command it was started with.
            std::wstring Running;
            std::unique_ptr<Native::ChildProcess> Process;
            /// Counts its processes, so that one's last words are not taken
            /// for the next one's.
            int Generation{ 0 };
            /// "running", "stopped", "ended" or "failed".
            std::wstring State{ L"stopped" };
            long long Code{ 0 };
            /// Why it could not start: "folder" or "start".
            std::wstring Problem;
            bool Stopping{ false };
            Core::Serve::Output Output;
            /// How much of the output the window and the file have.
            unsigned long long Sent{ 0 }, Logged{ 0 };
            size_t SentFrom{ 0 };
        };

        Server* Find(std::wstring const& id);
        void Start(Server& server);
        void Stop(Server& server);
        void OnClosed(std::wstring const& id, int generation);
        void Tell(Server const& server);
        void SendOutput(Server& server, bool whole);
        /// servers.json, when what it says has changed, and the output files.
        void WriteState();
        void WriteLogs(bool now);
        void Soon();

        winrt::Windows::System::DispatcherQueue m_dispatcher{ nullptr };
        winrt::Windows::System::DispatcherQueueTimer m_timer{ nullptr };
        Jobs m_jobs;
        std::function<void(Core::Json::Value const&)> m_send;
        std::vector<Core::Store::ProjectRecord> m_projects;
        std::vector<std::unique_ptr<Server>> m_all;
        /// The one whose output the window shows.
        std::wstring m_watched;
        std::string m_stateText;
        ULONGLONG m_loggedAt{ 0 };
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
    };
}
