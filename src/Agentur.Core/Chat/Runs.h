#pragma once

#include <vector>
#include "Chat/Describe.h"

namespace Agentur::Core::Chat
{
    /// Commands, reads, searches and web lookups in a row, folded into one
    /// line that sums them up (DESIGN.md section 8, "Summary line").
    struct Run
    {
        /// Named after its first item, so it stays the same while it grows.
        std::wstring Id;
        /// The items in it, thoughts and answered permissions among them.
        std::vector<std::wstring> Members;
        std::wstring Line;
        /// "1 failed", or empty.
        std::wstring Failed;
        std::wstring Icon;
        bool Running{ false };
        bool operator==(Run const&) const = default;
        Json::Value ToJson() const;
    };

    /// All the runs of two or more, for items in their order. A sub-agent's
    /// are runs of their own. None when details are shown.
    std::vector<Run> RunsIn(std::vector<Item const*> const& items, Setting const& setting);
}
