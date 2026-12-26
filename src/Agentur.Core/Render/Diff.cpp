#include "pch.h"
#include "Render/Diff.h"
#include <algorithm>
#include <cstdint>

namespace Agentur::Core::Render
{
    namespace
    {
        /// Beyond this many comparisons the middle is shown as taken out and
        /// put in whole: right, only less fine.
        constexpr size_t MostCells = 4'000'000;
    }

    std::vector<std::wstring> SplitLines(std::wstring_view text)
    {
        std::vector<std::wstring> lines;
        while (!text.empty())
        {
            auto end = text.find(L'\n');
            auto line = text.substr(0, end);
            if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);
            lines.emplace_back(line);
            if (end == std::wstring_view::npos) break;
            text.remove_prefix(end + 1);
        }
        return lines;
    }

    std::vector<DiffRow> Diff(std::wstring_view before, std::wstring_view after)
    {
        auto a = SplitLines(before), b = SplitLines(after);
        size_t start = 0;
        while (start < a.size() && start < b.size() && a[start] == b[start]) ++start;
        size_t endA = a.size(), endB = b.size();
        while (endA > start && endB > start && a[endA - 1] == b[endB - 1]) --endA, --endB;

        std::vector<DiffRow> rows;
        auto same = [&](size_t i, size_t j) { rows.push_back({ L' ', static_cast<int>(i + 1), static_cast<int>(j + 1), a[i] }); };
        auto out = [&](size_t i) { rows.push_back({ L'-', static_cast<int>(i + 1), 0, a[i] }); };
        auto in = [&](size_t j) { rows.push_back({ L'+', 0, static_cast<int>(j + 1), b[j] }); };

        for (size_t i = 0; i < start; ++i) same(i, i);

        size_t n = endA - start, m = endB - start;
        size_t i = 0, j = 0;
        if (n && m && n * m <= MostCells)
        {
            // The longest run of lines both have, from each point to the end.
            std::vector<uint32_t> longest((n + 1) * (m + 1));
            auto at = [&](size_t x, size_t y) -> uint32_t& { return longest[x * (m + 1) + y]; };
            for (size_t x = n; x-- > 0;)
                for (size_t y = m; y-- > 0;)
                    at(x, y) = a[start + x] == b[start + y] ? at(x + 1, y + 1) + 1 : (std::max)(at(x + 1, y), at(x, y + 1));
            while (i < n && j < m)
            {
                if (a[start + i] == b[start + j]) same(start + i++, start + j++);
                else if (at(i + 1, j) >= at(i, j + 1)) out(start + i++);
                else in(start + j++);
            }
        }
        while (i < n) out(start + i++);
        while (j < m) in(start + j++);

        for (size_t k = 0; endA + k < a.size(); ++k) same(endA + k, endB + k);
        return rows;
    }

    int Added(std::vector<DiffRow> const& rows)
    {
        return static_cast<int>(std::count_if(rows.begin(), rows.end(), [](auto const& r) { return r.Kind == L'+'; }));
    }

    int Removed(std::vector<DiffRow> const& rows)
    {
        return static_cast<int>(std::count_if(rows.begin(), rows.end(), [](auto const& r) { return r.Kind == L'-'; }));
    }
}
