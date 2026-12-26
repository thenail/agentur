#pragma once

#include <optional>
#include <string>
#include <vector>
#include "Chat/Words.h"
#include "Json.h"

namespace Agentur::Core::Chat
{
    /// A form that an agent, or a tool of its, wants filled in: MCP's
    /// "elicitation" (DESIGN.md section 8). The fields come as JSON Schema,
    /// of which only a few plain kinds are allowed.
    struct Form
    {
        struct Field
        {
            enum class Kind { Text, Number, Integer, YesNo, Choice, Choices };
            struct Option
            {
                std::wstring Value;
                std::wstring Label;
            };

            std::wstring Name;
            Kind Is{ Kind::Text };
            std::wstring Title;
            std::wstring Description;
            /// "email", "uri", "date" or "date-time", or empty.
            std::wstring Format;
            std::vector<Option> Options;
            bool Required{ false };
            /// Of a number; of a text's length; of how many are chosen.
            std::optional<double> Least, Most;
            Json::Value Default;
            /// Words of one's own will do too.
            bool Other{ false };
        };

        std::vector<Field> Fields;
        /// There is a field of a kind that cannot be shown: it can only be
        /// declined.
        bool Unknown{ false };

        /// From the request, as Claude Code words it: requested_schema, and
        /// "own" when it is the agent itself that asks.
        static Form Read(Json::Value const& request);

        /// What to answer with, from what the page sent as { content: {} }.
        /// Nothing when something is missing or not as it must be. Fields
        /// left empty are left out.
        std::optional<Json::Value> Take(Json::Value const& answer) const;

        /// The fields for the page.
        Json::Value ToView() const;
        /// An answer in words: [{ name, text }].
        Json::Value Tell(Json::Value const& content, Say const& say) const;
    };
}
