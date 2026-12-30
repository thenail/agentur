#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "Agents/Message.h"
#include "Chat/Context.h"
#include "Chat/Item.h"
#include "Chat/Mentions.h"
#include "Usage/Plan.h"
#include "Usage/Report.h"

namespace Agentur::Core::Agents
{
    /// More of a tool's output than this is cut (DESIGN.md section 7).
    inline constexpr size_t MostOutput = 256 * 1024;
    void Cut(std::wstring& text);

    struct Model
    {
        std::wstring Value;
        std::wstring Name;
        std::wstring Description;
        /// What it stands for, such as "default" for "claude-opus-5-5".
        std::wstring Resolved;
        /// The effort levels it takes; none when it has no such choice.
        std::vector<std::wstring> Efforts;
        bool Auto{ false };
    };

    /// How much the agent asks. The same few values for every agent, so that
    /// one menu does for them all: "default" (ask first), "acceptEdits",
    /// "plan", "auto" and "bypassPermissions". Anything else is the agent's
    /// own, with its own name for it.
    struct Mode
    {
        std::wstring Value;
        std::wstring Name;
        bool operator==(Mode const&) const = default;
    };

    /// Whether the conversation can be followed and steered from the agent's
    /// own app on a phone, and in a browser.
    struct Remote
    {
        enum class State { Off, Connecting, On };
        State Is{ State::Off };
        /// Where, in a browser; may be empty though it is on.
        std::wstring Url;
        /// The agent has said that it cannot be, for this account.
        bool Refused{ false };
        bool operator==(Remote const&) const = default;
    };

    /// One conversation with an agent, whichever it is: takes the lines its
    /// process writes, keeps the conversation's items, and writes the lines
    /// that answer it (DESIGN.md section 6). No process, no threads and no
    /// clock of its own, so that recordings can be played through it in tests.
    class Session
    {
    public:
        /// One line to the process, false when it is gone.
        using Sender = std::function<bool(std::string const&)>;

        explicit Session(Sender send, std::function<double()> now = {});
        virtual ~Session() = default;
        Session(Session const&) = delete;
        Session& operator=(Session const&) = delete;

        /// Takes up one from before: its id, to resume it with, and those of
        /// its items that what comes may change or repeat. run is put in the
        /// ids of new items, so that they are not taken for old ones.
        void Load(std::wstring id, std::wstring run, std::vector<Chat::Item> items = {});

        /// Where the agent works.
        void SetFolder(std::wstring folder) { m_folder = std::move(folder); }

        // -------------------------------------------------- to the agent

        /// A process has started, the first or a later one.
        virtual void Start() = 0;
        /// Waits for the process to be ready, if it is not.
        virtual void Say(Message message) = 0;
        /// Whether a message can be given to the turn that is running.
        virtual bool CanGive() const { return false; }
        /// The agent reads it after the step it is at.
        virtual void Give(Message) {}
        /// Those given that it had not read when it was stopped or ended.
        std::vector<Message> TakeUnread() { return std::exchange(m_unread, {}); }
        /// The user's answer to an open request, from the chat page. False,
        /// and nothing sent, when the request is no longer open or the answer
        /// is not a whole one. By card:
        ///   permission  { choice: "allow" | "always" | "deny", text? }
        ///   plan        { choice: "approve" | "edits" | "keep", text? }
        ///   question    { answers: [{ chosen: [label], other? }] } or { response }
        ///   form        { choice: "accept", content: { name: value } } or { choice: "decline" }
        virtual bool Answer(std::wstring const& id, Json::Value const& answer) = 0;
        virtual void Stop() = 0;
        virtual void StopTask(std::wstring const&) {}
        /// Asks for what the running background tasks have written.
        virtual void AskForOutput() {}
        /// From the next turn, when one is running.
        virtual void SetModel(std::wstring const& model) = 0;
        virtual void SetEffort(std::wstring const& effort) = 0;
        virtual void SetMode(std::wstring const& mode) = 0;
        /// name: what it is called there. For agents that can (Agent::Remote).
        virtual void SetRemote(bool, std::wstring const& /*name*/) {}

        // ------------------------------------------------ from the agent

        virtual void Receive(std::string_view line) = 0;
        /// The process has ended; errors is the last it wrote there.
        virtual void Ended(std::wstring_view errors) = 0;

        // ---------------------------------------------- the conversation

        std::vector<Chat::Item> const& Items() const { return m_items; }
        /// The items changed since last asked, oldest first, as they are now;
        /// one taken back is among them, marked Removed.
        std::vector<Chat::Item> TakeChanged();

        bool Ready() const { return m_ready; }
        /// It could not begin, and only another process can.
        bool Broken() const { return m_broken; }
        /// A turn is running.
        bool Working() const { return m_working; }
        /// Something waits for the user.
        virtual bool Waiting() const = 0;
        bool HasTasks() const;
        /// Something is left that ends with the process: a task in the
        /// background, or a time set to go on.
        virtual bool HasWork() const { return HasTasks(); }
        Agents::Remote const& Remote() const { return m_remote; }
        std::wstring const& Id() const { return m_id; }
        std::wstring const& Model() const { return m_model; }
        std::wstring const& Mode() const { return m_mode; }
        /// How many tokens the reply that is being written has, about; 0 when
        /// none is, and for an agent that does not tell.
        double Writing() const { return m_writing; }
        /// The level chosen, to start a process with. Empty when none was.
        std::wstring const& Effort() const { return m_effort; }
        /// The one in use. Empty when it is not known.
        std::wstring const& EffortInUse() const { return m_effortInUse; }
        /// The agent's own title for the conversation, or empty.
        std::wstring const& Title() const { return m_title; }

        /// What can be chosen; none before the agent has said it.
        virtual std::vector<Agents::Model> Models() const = 0;
        /// What can be chosen now, and the one in use whatever it is.
        virtual std::vector<Agents::Mode> Modes() const = 0;
        /// What can be written after a "/"; none before the agent has said it.
        std::vector<Chat::Command> const& Commands() const { return m_commands; }

        /// What the agent thinks the user may say next, on one line; empty
        /// when it has no idea, and while it works.
        std::wstring Suggested() const { return Working() || Waiting() ? std::wstring() : m_suggested; }

        /// What it takes up of the model's room, with the room if it is known.
        Chat::Context Context() const;
        void SetContext(Chat::Context context) { m_context = std::move(context); }
        /// The most each model holds, by the service's names. Learned as it
        /// goes, and worth keeping: a resumed conversation does not say it
        /// at once.
        std::map<std::wstring, double> const& Rooms() const { return m_rooms; }
        void SetRooms(std::map<std::wstring, double> rooms) { m_rooms = std::move(rooms); }

        /// The limits of the user's plan, when it has told of them since last
        /// asked. They are the account's, and not only this conversation's.
        std::vector<Usage::Limit> TakeLimits() { return std::exchange(m_limits, {}); }

        /// Something that Agentur has seen itself, among what is said.
        void Tell(std::wstring name, Json::Value input);
        /// The model and effort the user has chosen, as a line across the
        /// conversation: { model, effort }. Chosen again before anything else
        /// is said, the same line says the new choice.
        void Chose(Json::Value input);

        /// What the agent is at right now, or nothing.
        Chat::Item const* Doing() const;

    protected:
        Chat::Item* Find(std::wstring_view id);
        Chat::Item& Add(Chat::Item item);
        /// The agent's task list as it is now. It is kept as Chat::TodoNow for
        /// what comes later, and shown on one line in each turn that has it.
        void KeepTodo(Json::Value list, std::wstring const& by);
        /// What the user has said, as they see it.
        void AddSaid(Message const& message);
        void Touch(std::wstring const& id);
        void Finish(Chat::Item& item, Chat::State state);
        Chat::Item& Notice(std::wstring name, std::wstring text = {}, Json::Value input = {}, Chat::State state = Chat::State::Done);
        /// A message there is no wording for: shown as what it holds.
        void Other(std::wstring const& type, Json::Value const& message);
        std::wstring NewId(wchar_t const* prefix);

        Sender m_send;
        std::function<double()> m_now;

        std::vector<Chat::Item> m_items;
        std::vector<Chat::Command> m_commands;
        std::wstring m_suggested;

        bool m_ready{ false };
        bool m_broken{ false };
        bool m_working{ false };
        bool m_stopping{ false };
        /// The turn has shown the user something.
        bool m_saidSomething{ false };
        int m_numbered{ 0 };
        std::wstring m_run;
        /// The time of what is being replayed; 0 when it is all live.
        double m_replayed{ 0 };
        /// Tokens in the reply the model is writing.
        double m_writing{ 0 };
        Agents::Remote m_remote;
        Chat::Context m_context;
        std::vector<Usage::Limit> m_limits;
        std::vector<Message> m_unread;
        std::map<std::wstring, double> m_rooms;
        std::wstring m_folder;
        std::wstring m_id, m_model, m_mode, m_effort, m_effortInUse, m_title;

    private:
        std::map<std::wstring, size_t, std::less<>> m_index;
        std::vector<std::wstring> m_changed;
    };
}
