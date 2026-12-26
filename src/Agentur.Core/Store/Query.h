#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Agentur::Core::Store
{
    /// What is written in the search box (DESIGN.md section 7): plain words,
    /// "words in a row", and project:, agent:, is:, file:, before: and
    /// after:. Anything else with a colon is taken as words.
    struct Query
    {
        std::vector<std::wstring> Words;
        std::vector<std::wstring> Files;
        std::wstring Project;
        std::wstring Agent;
        bool Waiting{ false }, Working{ false };
        /// Milliseconds since 1970; 0 for none. Before is not included.
        double Before{ 0 }, After{ 0 };

        bool Empty() const { return Words.empty() && Files.empty() && !HasConditions(); }
        bool HasConditions() const { return !Project.empty() || !Agent.empty() || Waiting || Working || Before || After; }

        static Query Parse(std::wstring_view text);

        /// For FTS5: each word in quotes, so that nothing in it is taken for
        /// the search's own language, and the last one as a beginning.
        static std::string ForFts(std::vector<std::wstring> const& words);
    };
}
