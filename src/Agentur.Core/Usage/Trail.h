#pragma once

#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace Agentur::Core::Usage
{
    /// What something took during the last minute, for the lines on the
    /// resource use page.
    class Trail
    {
    public:
        static constexpr double Length = 60;

        /// at: seconds, on a clock that never goes back. A value below 0 is
        /// not known, and leaves a gap.
        void Add(double at, double value);
        /// Whether nothing is left of it by then.
        bool Over(double now) const { return m_points.empty() || now - m_points.back().first > Length; }
        /// The lowest and the highest of the minute.
        std::optional<std::pair<double, double>> Range(double now) const;
        /// Where the lines go in an area of this size, with now at its right
        /// and top at its upper edge. More than one when it was not measured
        /// in between.
        using Points = std::vector<std::pair<double, double>>;
        std::vector<Points> Lines(double now, double width, double height, double top) const;
        /// The one closest to so many seconds ago: how long ago it really
        /// was, and the value.
        std::optional<std::pair<double, double>> Near(double now, double ago) const;

    private:
        std::deque<std::pair<double, double>> m_points;
    };
}
