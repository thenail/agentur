#pragma once

#include <string>
#include <vector>
#include "Json.h"

/// What a conversation is made of, whichever agent it is with (DESIGN.md
/// section 6). The agents' own messages are turned into these in Agents/;
/// Describe turns them into what the user sees.
namespace Agentur::Core::Chat
{
    enum class Kind
    {
        User,     // Text: what the user wrote
        Answer,   // Text: Markdown, grows while Running
        Thinking, // Text: may stay empty, when the agent does not send it
        Activity, // Name: the tool. Input, Output and Text as it gave them
        Request,  // Name: the tool, or what is asked. Waits while Open
        Task,     // Name: what runs in the background. Text: latest output
        Todo,     // Input: the agent's task list, one item in each turn, updated in place
        Notice,   // Name: which one. Text: what the agent said about it
    };

    enum class State { Running, Open, Done, Failed, Denied, Stopped, Withdrawn };

    /// The id of the task list as it is now, which goes on from turn to turn
    /// and is not shown itself.
    constexpr wchar_t TodoNow[] = L"todo";

    struct Item
    {
        std::wstring Id;
        /// The sub-agent's call this belongs under, or empty.
        std::wstring Parent;
        Chat::Kind Kind{ Chat::Kind::Notice };
        Chat::State State{ Chat::State::Done };
        std::wstring Name;
        std::wstring Text;
        Json::Value Input;
        Json::Value Output;
        /// What else came with a request: its reason, what "always" would mean.
        Json::Value Details;
        /// Pictures a tool returned, as data: addresses.
        std::vector<std::wstring> Images;
        /// Milliseconds since 1970; 0 when not known.
        double Started{ 0 };
        double Ended{ 0 };
        /// Taken back by the agent: to be removed from the chat.
        bool Removed{ false };

        Json::Value ToJson() const;
        static Item FromJson(Json::Value const& value);
    };
}
