#pragma once

#include <map>
#include <string>
#include "Chat/Words.h"
#include "Json.h"

namespace Agentur::Core::Chat
{
    /// How much of what the model can hold at once a conversation takes up,
    /// and how long the service keeps it at hand (DESIGN.md section 8,
    /// "Context gauge" and "Cache expiry").
    struct Context
    {
        /// Tokens in the latest request and its reply; 0 when not known.
        double Used{ 0 };
        /// The most the model holds; 0 when not known.
        double Room{ 0 };
        /// When the latest reply came.
        double At{ 0 };
        /// Minutes the cache lives after each use; 0 when not known.
        int Lifetime{ 0 };
        /// The model that replied, by the service's own name.
        std::wstring Model;
        /// Paid by use, with an API key, and not by a plan with limits.
        bool ByUse{ false };

        /// Takes in a reply's "usage". Zeros are kept out of it: a reply that
        /// wrote nothing to the cache does not say how long it lives.
        void Take(Json::Value const& usage, double at);

        /// What it holds is no longer so: summarised, or another model.
        void Forget() { Used = At = 0; }

        Json::Value ToJson() const;
        static Context FromJson(Json::Value const& value);
    };

    /// The most the model holds, among what the models have said; 0 when it
    /// has said nothing.
    double RoomOf(std::map<std::wstring, double> const& rooms, std::wstring const& model);

    struct ContextWords
    {
        /// -1: no ring. 0 with an empty Amount: an empty one.
        int Percent{ -1 };
        /// "420,000 of 1,000,000 tokens".
        std::wstring Amount;
        /// "14:52", "Expired", or empty when it cannot be known.
        std::wstring Until;
        /// Minutes until then, "12m"; empty when it has expired.
        std::wstring Left;
        /// Long, and still at hand: changing the model has a price.
        bool Warm{ false };
    };

    ContextWords Tell(Context const& context, double now, Say const& say);
}
