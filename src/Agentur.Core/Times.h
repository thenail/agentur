#pragma once

#include <string>
#include <string_view>
#include "Chat/Words.h"

/// Times, as milliseconds since 1970 in UTC, the way both agents and the
/// store have them.
namespace Agentur::Core::Time
{
    double Now();

    /// "2026-12-25T21:14:05.123Z"; 0 when it is something else.
    double Parse(std::wstring_view iso);

    /// The clock, in the user's own format: "14:52".
    std::wstring Clock(double time);

    /// As short as can be told apart: the clock today, "Yesterday", the day
    /// of the week for a week, and then the date.
    std::wstring Ago(double time, double now, Chat::Say const& say, std::wstring const& language);

    /// For what is to come: the clock within a day, the day of the week
    /// before it within six, "Mon 12:00", and otherwise the date.
    std::wstring Ahead(double time, double now, std::wstring const& language);

    /// For what is grouped by day: "Today", "Yesterday", the day of the week
    /// for a week, and then the date.
    std::wstring Day(double time, double now, Chat::Say const& say, std::wstring const& language);

    /// For the end of a row: "now", "5m", "15h", "3d", "7w", "2y".
    std::wstring Short(double time, double now, Chat::Say const& say);
}
