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
        /// What the clock counts from: when the turn began, or the user's
        /// last message if it came later, since a message given while the
        /// agent works does not begin a turn of its own. 0 when not known.
        double Since{ 0 };
        bool operator==(Progress const&) const = default;
    };

    /// items in their order; since is when the turn began, 0 when not known.
    Progress ProgressOf(std::vector<Item const*> const& items, double since, Setting const& setting);

    /// How fast the agent writes now: tokens a second over the last seconds,
    /// from what the session tells of the reply it is writing.
    class Speed
    {
    public:
        /// now: seconds, on any clock that only goes forward. writing: the
        /// tokens of the reply being written, which begins at 0 with each one.
        void Take(double now, double writing);
        /// 0 until a second has passed, and again when nothing has come for
        /// Window seconds.
        double PerSecond(double now) const;
        void Clear() { *this = {}; }
        static constexpr double Window = 5;

    private:
        double m_last{ 0 }, m_sum{ 0 };
        /// When, and how many had been written by then, in this turn.
        std::vector<std::pair<double, double>> m_seen;
    };

    /// What Speed said, a second at a time, for the graph of the last minute
    /// that a click on it opens, drawn as Task Manager draws the processor.
    class Pace
    {
    public:
        /// second: whole seconds, on the same clock as Speed's. The seconds in
        /// between, of which nothing was told, wrote nothing; the same second
        /// again takes the place of what it said before.
        void Add(long long second, double perSecond);
        /// Oldest first, the last of them now; at most Length.
        std::vector<double> const& Values() const { return m_values; }
        /// The second of the last value; 0 while there is none.
        long long Last() const { return m_last; }
        double Highest() const;
        double Average() const;
        void Clear() { *this = {}; }
        /// A minute from the first to the last.
        static constexpr size_t Length = 61;
        /// The top of the graph: the first of 10, 20, 50, 100, 200 ... that
        /// highest does not go above.
        static double Top(double highest);

    private:
        std::vector<double> m_values;
        long long m_last{ 0 };
    };
}
