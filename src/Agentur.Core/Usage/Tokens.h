#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>
#include "Chat/Words.h"
#include "Json.h"

/// How many tokens the models have read and written (DESIGN.md section 8,
/// "Token use"). Counted from what the agents write down themselves.
namespace Agentur::Core::Usage
{
    /// One reply of a model, as the service counted it.
    struct Reply
    {
        /// The service's own. A copy of a conversation has the same replies,
        /// and they were paid for once.
        std::wstring Id;
        double Time{ 0 };
        std::wstring Model;
        /// Empty when the agent did not write it down.
        std::wstring Effort;
        /// Read anew, kept in the cache, and taken from it. Together they are
        /// the input.
        double Fresh{ 0 }, Kept{ 0 }, Cached{ 0 };
        double Output{ 0 };
        bool operator==(Reply const&) const = default;
    };

    /// In place of a conversation: those that are deleted, all together.
    constexpr wchar_t Deleted[] = L"deleted";

    /// All replies of one day with one model and effort.
    struct Tokens
    {
        /// "2026-12-26", where the user is.
        std::wstring Day;
        /// The project or the conversation; empty when it is only one.
        std::wstring Of;
        std::wstring Model, Effort;
        double Input{ 0 }, Cached{ 0 }, Output{ 0 };
        bool operator==(Tokens const&) const = default;

        Json::Value ToJson() const;
        static Tokens FromJson(Json::Value const& value);
    };

    /// "claude-opus-5-6" as "Opus 5.6".
    std::wstring ModelName(std::wstring_view model);

    struct TokenPage
    {
        std::vector<Tokens> All;
        /// What Of stands for, and the link each has: "project:3". Without
        /// names there is no such list.
        /// Deleted is among them, when there are such.
        std::map<std::wstring, std::wstring> Names;
        std::wstring OfWhat, Link;
        /// The latest so many days; 0 is all of them.
        int Days{ 30 };
        /// Files are still being read.
        bool Counting{ false };
        /// Lines of all that was used, one for each model and effort, instead of bars.
        bool Line{ false };
    };

    /// As the page Chat\list.js has it: { choices, charts, tables, nothing?, note }.
    Json::Value TokenView(TokenPage const& page, double now, Chat::Say const& say, std::wstring const& language);
}
