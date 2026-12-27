#pragma once

#include <string>
#include <vector>
#include "Chat/Words.h"
#include "Json.h"

namespace Agentur::Core::Usage
{
    /// One of the limits of the user's plan with an agent's maker.
    struct Limit
    {
        /// Claude's "five_hour", "seven_day" and for one model
        /// "seven_day_opus"; Copilot's "premium_interactions" and "chat".
        std::wstring Kind;
        /// How much of it is used, from 0 to 100.
        double Percent{ 0 };
        /// When it begins again; 0 when not known.
        double Resets{ 0 };
        /// The model it is for, by the name its maker shows; empty for all.
        std::wstring Model{};
        bool operator==(Limit const&) const = default;
    };

    /// How much of the plan is used, as the agent's own program tells it
    /// (DESIGN.md section 8, "Plan usage"). Nothing is known for one that is
    /// paid by use.
    struct Plan
    {
        /// When it was told.
        double At{ 0 };
        std::vector<Limit> Limits;

        /// Those not among them stay as they were, or go when these are all
        /// there are. False when nothing the user would see is different.
        bool Take(std::vector<Limit> const& limits, double at, bool all = false);

        Json::Value ToJson() const;
        static Plan FromJson(Json::Value const& value);
    };

    struct PlanLine
    {
        std::wstring Name;
        int Percent{ 0 };
        /// Nearly used up.
        bool High{ false };
        /// "resets Mon 12:00", or empty.
        std::wstring Resets;
        bool operator==(PlanLine const&) const = default;
    };

    struct PlanWords
    {
        /// Of the first limit, for the ring; -1 when there is none.
        int Percent{ -1 };
        /// How long that one is: "5h".
        std::wstring Label;
        /// Any of them is nearly used up.
        bool High{ false };
        /// "Claude plan"
        std::wstring Title;
        std::vector<PlanLine> Lines;
        /// All of it as text.
        std::wstring Tip;
    };

    PlanWords Tell(Plan const& plan, std::wstring const& agent, double now, Chat::Say const& say, std::wstring const& language);
}
