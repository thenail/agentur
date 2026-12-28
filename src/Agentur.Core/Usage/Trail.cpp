#include "pch.h"
#include "Usage/Trail.h"
#include <algorithm>
#include <cmath>

namespace Agentur::Core::Usage
{
    namespace
    {
        /// Longer than this between two, and nobody knows what was there.
        constexpr double Gap = 10;
    }

    void Trail::Add(double at, double value)
    {
        if (value >= 0) m_points.emplace_back(at, value);
        while (!m_points.empty() && at - m_points.front().first > Length) m_points.pop_front();
    }

    std::optional<std::pair<double, double>> Trail::Range(double now) const
    {
        std::optional<std::pair<double, double>> range;
        for (auto const& [at, value] : m_points)
        {
            if (now - at > Length) continue;
            if (!range) range = { value, value };
            range->first = (std::min)(range->first, value);
            range->second = (std::max)(range->second, value);
        }
        return range;
    }

    std::vector<Trail::Points> Trail::Lines(double now, double width, double height, double top) const
    {
        std::vector<Points> lines;
        double last = 0;
        for (auto const& [at, value] : m_points)
        {
            if (now - at > Length) continue;
            if (lines.empty() || at - last > Gap) lines.emplace_back();
            last = at;
            lines.back().emplace_back(width * (1 - (now - at) / Length), height * (1 - (top > 0 ? std::clamp(value / top, 0.0, 1.0) : 0)));
        }
        // One alone is no line yet.
        std::erase_if(lines, [](auto const& line) { return line.size() < 2; });
        return lines;
    }

    std::optional<std::pair<double, double>> Trail::Near(double now, double ago) const
    {
        std::optional<std::pair<double, double>> nearest;
        for (auto const& [at, value] : m_points)
            if (auto was = now - at; was <= Length && (!nearest || std::abs(was - ago) < std::abs(nearest->first - ago))) nearest = { was, value };
        return nearest;
    }
}
