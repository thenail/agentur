#pragma once

#include <string>
#include <vector>
#include <memory>
#include "Agents/Session.h"
#include "Chat/Describe.h"

/// A conversation recorded from the real tool (tests\transcripts), and the
/// texts as strings.csv has them.
namespace Recording
{
    struct Line
    {
        bool FromAgent;
        Agentur::Core::Json::Value Message;
    };

    /// "copilot/work"; without a folder it is one of Claude's.
    std::vector<Line> Load(std::wstring const& name);
    /// All of them, with their folders.
    std::vector<std::wstring> Names();
    /// A session of the agent that a recording is of.
    std::unique_ptr<Agentur::Core::Agents::Session> SessionFor(std::wstring const& name, Agentur::Core::Agents::Session::Sender send);

    /// Plays the agent's side through a session, with what our side said
    /// where it said it. sent gets every line the session writes.
    void Play(std::vector<Line> const& lines, Agentur::Core::Agents::Session& session, std::vector<std::string>& sent);

    /// English, from strings.csv. A key that is not there fails the test.
    Agentur::Core::Chat::Setting English();
}
