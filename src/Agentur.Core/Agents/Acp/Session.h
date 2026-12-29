#pragma once

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "Agents/Session.h"

/// The Agent Client Protocol, as GitHub Copilot speaks it: JSON-RPC 2.0, one
/// object per line (DESIGN.md section 6). Recorded from Copilot CLI 1.0.129.
namespace Agentur::Core::Agents::Acp
{
    std::vector<std::wstring> Arguments();

    /// To ask how much of the plan is used, which it does not tell over ACP:
    /// its other protocol, where each message has its length before it. Takes
    /// what it has read off what was heard.
    std::vector<std::wstring> PlanArguments();
    std::vector<std::string> PlanQuestion();
    std::optional<std::vector<Usage::Limit>> PlanAnswer(std::string& heard);

    /// A request of ours, or a notification when id is 0.
    std::string Message(int id, wchar_t const* method, Json::Value params);
    /// The first one, which says what Agentur can show.
    std::string Initialize(int id);

    class Session : public Agents::Session
    {
    public:
        using Agents::Session::Session;

        void Start() override;
        void Say(Agents::Message message) override;
        bool Answer(std::wstring const& id, Json::Value const& answer) override;
        void Stop() override;
        void SetModel(std::wstring const& model) override;
        void SetEffort(std::wstring const& effort) override;
        void SetMode(std::wstring const& mode) override;
        void Receive(std::string_view line) override;
        void Ended(std::wstring_view errors) override;
        bool Waiting() const override { return !m_requests.empty(); }
        std::vector<Agents::Model> Models() const override;
        std::vector<Agents::Mode> Modes() const override;

    private:
        /// What can be chosen for the conversation: its mode, its model...
        struct Option
        {
            std::wstring Id, Category, Current;
            std::vector<Agents::Model> Values;
        };
        struct Open
        {
            Json::Value RequestId;
            /// The choices of a permission: "allow_once" and its id.
            std::map<std::wstring, std::wstring> Choices;
            bool Form{ false };
        };

        int Ask(wchar_t const* method, Json::Value params);
        void Reply(Json::Value const& id, Json::Value result);
        /// About this conversation.
        Json::Value About() const;

        void OnResponse(Json::Value const& message);
        void OnBegun(Json::Value const& result);
        void OnNotBegun(Json::Value const& error);
        void OnPrompted(Json::Value const& message);
        void OnRequest(Json::Value const& message);
        void OnPermission(Json::Value const& id, Json::Value const& params);
        void OnForm(Json::Value const& id, Json::Value const& params);
        void OnUpdate(Json::Value const& update);
        void OnWords(Json::Value const& update, Chat::Kind kind);
        void OnOwnWords(std::wstring const& text);
        void OnToolCall(Json::Value const& update);
        void OnUserWords(Json::Value const& update);
        std::wstring ParentOf(Json::Value const& update);

        Option const* Of(wchar_t const* category) const;
        void TakeOptions(Json::Value const& holder);
        void SeeOptions();
        void Choose(wchar_t const* category, std::wstring const& value);
        void SendChoices();
        /// What was said waits until everything is as it was chosen.
        void Pump();
        void EndWords(std::wstring const& parent, std::wstring const& but);
        void EndTurn(Chat::State state);
        void Cancel();
        /// Takes in what the agent says the conversation holds, less what is
        /// here already.
        void Merge();
        void Failed(std::wstring const& text, double code = 0);

        int m_asked{ 0 };
        /// Requests of ours, waiting for an answer: what each is about.
        std::map<int, std::wstring> m_waiting;
        std::map<std::wstring, Open> m_requests; // by item
        std::vector<Option> m_options;
        /// Chosen, and not told to the process yet.
        bool m_modelChosen{ false }, m_effortChosen{ false }, m_modeChosen{ false };
        /// Changes the agent has not answered yet.
        int m_settling{ 0 };
        std::deque<Agents::Message> m_unsent;
        bool m_prompting{ false };
        /// The conversation as the agent repeats it when it is taken up again.
        std::unique_ptr<Session> m_replay;
        bool m_isReplay{ false };
        /// What is being written now, by the sub-agent it is from.
        std::map<std::wstring, std::wstring> m_writing;
        /// Copilot's own words now, such as a command's answer.
        std::wstring m_own;
        /// The call each sub-agent was begun with.
        std::map<std::wstring, std::wstring> m_agents;
        /// To be said when the turn is over.
        std::wstring m_after;
        /// The user refused a call in this turn, which OpenCode ends then as
        /// if it was stopped.
        bool m_denied{ false };
    };
}
