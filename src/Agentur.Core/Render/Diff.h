#pragma once

#include <string>
#include <string_view>
#include <vector>

/// What changed between two texts, line by line.
namespace Agentur::Core::Render
{
    struct DiffRow
    {
        /// ' ' unchanged, '-' taken out, '+' put in, '~' lines left out here.
        wchar_t Kind{ L' ' };
        /// Line numbers before and after, from 1; 0 where there is none.
        int Old{ 0 };
        int New{ 0 };
        std::wstring Text;
    };

    std::vector<DiffRow> Diff(std::wstring_view before, std::wstring_view after);

    int Added(std::vector<DiffRow> const& rows);
    int Removed(std::vector<DiffRow> const& rows);

    /// A text's lines, without their endings; a last empty one left out.
    std::vector<std::wstring> SplitLines(std::wstring_view text);
}
