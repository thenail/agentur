#include "pch.h"
#include "Agents/Turns.h"

namespace Agentur::Core::Agents
{
    std::vector<std::wstring> Next(std::vector<Turn> const& all, int most)
    {
        auto left = most - static_cast<int>(std::count_if(all.begin(), all.end(), [](auto const& each) { return each.Working; }));
        std::vector<Turn const*> wanting;
        for (auto const& each : all)
            if (each.Wants && !each.Working) wanting.push_back(&each);
        std::stable_sort(wanting.begin(), wanting.end(), [](auto a, auto b) { return a->Since < b->Since; });
        std::vector<std::wstring> next;
        for (auto each : wanting)
            if (left-- > 0) next.push_back(each->Conversation);
        return next;
    }
}
