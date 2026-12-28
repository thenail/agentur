#pragma once

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "Agents/Claude/Control.h"
#include "Agents/Session.h"

namespace Agentur::Core::Agents::Claude
{
    /// One conversation with Claude Code.
    class Session : public Agents::Session
    {
    public:
        using Agents::Session::Session;

        /// One record of a stored conversation (Transcript.h). at is its place
        /// in the file, which its items are named after.
        void Replay(Json::Value const& record, long long at);
        /// One of a sub-agent's own file: a step under the call that started it.
        void ReplayStep(Json::Value const& record, long long at, std::wstring const& call);
        /// Whether another program's turn goes on, as far as its last record
        /// tells.
        bool SeemsAtWork() const { return m_seemsAtWork && !SeemsToWait(); }
        /// It has asked something there that has no answer yet.
        bool SeemsToWait() const;
        /// When that turn began; 0 when that was before what has been read.
        double AtWorkSince() const { return m_seemsAtWork ? m_atWorkSince : 0; }

        void Start() override;
        void Say(Message message) override;
        bool CanGive() const override { return m_working && m_ready && !m_stopping; }
        void Give(Message message) override;
        bool Answer(std::wstring const& id, Json::Value const& answer) override;
        void Stop() override;
        void StopTask(std::wstring const& id) override;
        void AskForOutput() override;
        void SetModel(std::wstring const& model) override;
        void SetEffort(std::wstring const& effort) override;
        void SetMode(std::wstring const& mode) override;
        void SetRemote(bool on, std::wstring const& name) override;
        void Receive(std::string_view line) override;
        void Ended(std::wstring_view errors) override;
        bool Waiting() const override { return !m_requests.empty(); }
        bool HasWork() const override { return HasTasks() || !m_wakeups.empty(); }
        std::vector<Agents::Model> Models() const override { return m_about.Models; }
        std::vector<Agents::Mode> Modes() const override;

    private:
        struct Open
        {
            std::wstring RequestId;
            std::wstring ItemId;
        };
        struct Streamed
        {
            std::wstring ItemId;
            Chat::Kind Kind;
            bool Finished{ false };
        };

        std::wstring Send(Json::Value request);
        void TakeBack(std::wstring const& id);
        void Withdraw(std::wstring_view requestId, Chat::State state);
        /// goesOn: sub-agents in the background still wait for their answers.
        void EndTurn(Chat::State state, bool goesOn = false);
        void SendChoices();
        void Continued();

        void OnStream(Json::Value const& message);
        void OnAssistant(Json::Value const& message);
        void OnUser(Json::Value const& message);
        void OnToolResult(Json::Value const& block, Json::Value const& message);
        void OnToolCall(Json::Value const& block, std::wstring const& parent);
        void OnSystem(Json::Value const& message);
        /// Which MCP servers the agent has to do without.
        void OnServers(Json::Value const& servers);
        void OnTask(std::wstring const& subtype, Json::Value const& message);
        void OnResult(Json::Value const& message);
        void OnRequest(Json::Value const& message);
        void AskRemote(bool on);
        void OnRemote(Json::Value const& outer);
        void OnBridge(Json::Value const& message);
        void OnResponse(Json::Value const& message);
        void UpdateTodo(std::wstring const& tool, std::wstring const& call, Json::Value const& input, Json::Value const& output);
        void Unknown(std::wstring const& type, Json::Value const& message);
        void ReplayUser(Json::Value const& record);
        void ReplayTaskEnd(std::wstring_view text);
        void ReplayAsking(Json::Value const& record);
        void ReplayAnswer(Chat::Item& call, Json::Value const& block, Json::Value const& record);

        bool m_failedAlready{ false };
        bool m_seemsAtWork{ false };
        double m_atWorkSince{ 0 };
        /// When the record before was written.
        double m_before{ 0 };
        /// Turned on before the process was ready to be told.
        bool m_remoteWanted{ false };
        std::wstring m_remoteName;
        /// Which connection it is: what is said of an earlier one is old.
        std::optional<double> m_remoteEpoch;
        std::wstring m_initializeId;
        /// Chosen, and not told to the process yet.
        bool m_modelChosen{ false }, m_effortChosen{ false }, m_modeChosen{ false };
        /// What it last said, while another is on its way.
        std::wstring m_modeInUse;
        void TakeMode(std::wstring const& mode);
        Control::Session m_about;
        std::deque<Message> m_unsent;

        std::wstring m_message;
        std::vector<Streamed> m_blocks;
        /// The items that came of one of Claude Code's messages, by its uuid.
        std::map<std::wstring, std::vector<std::wstring>> m_byMessage;
        std::map<std::wstring, Open> m_requests;
        struct Given
        {
            Message What;
            std::wstring ItemId;
        };
        /// Given to a turn and not read yet, by the ids they were sent with.
        std::map<std::wstring, Given> m_given;
        /// Those told of, and whether some were still starting.
        std::map<std::wstring, std::wstring> m_serversTold;
        bool m_serversStart{ false };
        /// The background task that ended last, since the last turn began.
        std::wstring m_finishedTask;
        /// What Claude Code has been asked to go on with later: the ids of its
        /// schedules, and "wakeup".
        std::set<std::wstring> m_wakeups;
        /// Requests of ours, waiting for an answer: id, and what it is about.
        std::map<std::wstring, std::wstring> m_asked;
    };
}
