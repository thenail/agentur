#pragma once

#include "Chat/Item.h"

/// What is kept of what is long (DESIGN.md section 7).
namespace Agentur::Core::Chat
{
    /// As much of a tool's output as is kept.
    inline constexpr size_t MostOutput = 256 * 1024;

    /// Whether a tool wrote more than that. A change to a file never counts:
    /// it is what was done, not output.
    bool IsTooLong(Item const& item);

    /// The beginning of its output, with how many bytes are missing as
    /// "cut" in its Details, for Describe to say.
    Item Shortened(Item item);

    /// Enough of what a tool was given to tell it apart in a list.
    Json::Value Brief(Json::Value const& value);
}
