#pragma once

#include <string>
#include <vector>
#include "Json.h"

namespace Agentur::Core::Usage
{
    /// Something that took a share of the limits: a habit, or a skill, a
    /// plugin and the like. The shares overlap.
    struct Spent
    {
        std::wstring Name;
        /// What to do about it, or more of what is meant; or empty.
        std::wstring More;
        int Percent{ 0 };
        bool operator==(Spent const&) const = default;
    };

    struct Period
    {
        /// In the agent's own words, which are English.
        std::vector<Spent> Habits;
        std::vector<Spent> Extras;
        /// What to ask the agent for, to do something about them; or empty.
        std::wstring Fix;
        bool operator==(Period const&) const = default;
    };

    /// Whose plan it is, and what its limits went to, as the agent's own
    /// program tells it (DESIGN.md section 8, "Plan usage"). It is only
    /// shown: it is personal, and never written to a file or the log.
    struct Report
    {
        std::wstring Email, Organization, Plan;
        /// It told what the limits went to.
        bool Told{ false };
        Period Day, Week;

        Json::Value ToJson() const;
        static Report FromJson(Json::Value const& value);
        bool operator==(Report const&) const = default;
    };
}
