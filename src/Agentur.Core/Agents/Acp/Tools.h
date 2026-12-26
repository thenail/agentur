#pragma once

#include <vector>
#include "Chat/Item.h"
#include "Json.h"

/// What Copilot's tool calls are (DESIGN.md section 6). The Agent Client
/// Protocol gives a call a title and a rough kind but not the tool's name, so
/// it is told from what the tool was given. Everything that knows how
/// Copilot's own tools look is in this file; recorded from 1.0.129.
namespace Agentur::Core::Agents::Acp::Tools
{
    /// Puts in the item what the call is, in the words that Describe has for
    /// every agent: "Read" with "file_path", "Edit" with "old_string"...
    void Take(Chat::Item& item, Json::Value const& call);

    /// Puts in what came of it, and its state, once it has ended.
    void Finish(Chat::Item& item, Json::Value const& update);

    /// A change as Git writes it, as the hunks Describe takes.
    Json::Value HunksIn(std::wstring_view diff);
}
