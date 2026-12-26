#include "pch.h"
#include "Tasks/Net.h"

namespace Agentur::Core::Tasks
{
    namespace
    {
        std::wstring Upper(std::wstring text)
        {
            if (!text.empty()) CharUpperBuffW(text.data(), static_cast<DWORD>(text.size()));
            return text;
        }
    }

    Net::Net(Board const& board)
    {
        std::map<std::wstring, size_t> numbers;
        std::set<std::wstring> taken;
        for (auto const& task : board.Tasks)
        {
            if (!task.Understood) continue;
            // Of two with one number the first counts, as in Board::Find.
            auto id = Upper(task.Id);
            bool first = taken.insert(id).second;
            if (board.IsDone(task)) continue;
            if (first) numbers.emplace(id, All.size());
            All.push_back(&task);
        }
        Needs.resize(All.size());
        std::vector<std::vector<size_t>> holds(All.size());
        Level.resize(All.size());
        for (size_t i = 0; i < All.size(); ++i)
            for (auto const& id : All[i]->DependsOn)
            {
                auto other = numbers.find(Upper(id));
                if (other == numbers.end() || other->second == i || std::find(Needs[i].begin(), Needs[i].end(), other->second) != Needs[i].end()) continue;
                Needs[i].push_back(other->second);
                holds[other->second].push_back(i);
            }
        // Those in a circle never get their turn, and keep what they have.
        std::vector<size_t> open, ready;
        for (size_t i = 0; i < All.size(); ++i)
        {
            open.push_back(Needs[i].size());
            if (Needs[i].empty()) ready.push_back(i);
        }
        for (size_t n = 0; n < ready.size(); ++n)
            for (auto next : holds[ready[n]])
            {
                Level[next] = (std::max)(Level[next], Level[ready[n]] + 1);
                if (!--open[next]) ready.push_back(next);
            }
    }
}
