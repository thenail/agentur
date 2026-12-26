#pragma once

#include <vector>
#include "Chat/Describe.h"

namespace Agentur::Core::Chat
{
    /// What stands at the end of the chat while the agent works: what it is
    /// doing now, and how many steps it has taken in this turn. How much is
    /// left nobody knows, so that is not said (DESIGN.md section 8).
    struct Progress
    {
        std::wstring Line;
        /// "12 steps"; empty before the first, and when the turn began before
        /// the items that are here.
        std::wstring Steps;
        bool operator==(Progress const&) const = default;
    };

    /// items in their order; since is when the turn began, 0 when not known.
    Progress ProgressOf(std::vector<Item const*> const& items, double since, Setting const& setting);
}
