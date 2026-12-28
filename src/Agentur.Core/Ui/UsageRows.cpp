#include "pch.h"
#include "Ui/UsageRows.h"
#include "Central.h"
#include <algorithm>

namespace Agentur::Core::Ui
{
    std::vector<UsageRow> UsageRows(Usage::Shares const& shares, std::vector<Project> const& projects, std::vector<Json::Value> const& conversations,
                                    std::set<std::wstring> const& closed, std::set<std::wstring> const& open, Chat::Say const& say)
    {
        std::vector<UsageRow> rows;
        auto figures = [&](UsageRow& row, Usage::Use const& use, int limit = 0)
        {
            row.Cpu = Usage::Percent(use.Cpu);
            // No more than all may have is worth telling there.
            if (limit && use.Cpu >= 0) row.Cpu = say(L"UseOf", { row.Cpu, Usage::Percent(limit) });
            row.Memory = Usage::Bytes(use.Memory);
            row.Gpu = Usage::Percent(use.Gpu);
            row.Spoken = row.Title + L", CPU " + row.Cpu + L", " + say(L"UseMemory", { row.Memory }) + (use.Gpu < 0 ? L"" : L", GPU " + row.Gpu);
        };
        auto before = [](std::wstring const& a, std::wstring const& b)
        {
            return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a.c_str(), -1, b.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
        };

        auto programs = [&](Usage::Part const& part, std::wstring const& under, int depth)
        {
            for (auto const& program : part.Programs)
            {
                bool ended = program.Name.empty() && !program.Count, others = program.Name.empty() && !ended;
                UsageRow each{ UsageRow::Kind::Program, under + L"|" + program.Name + (others ? L"|" : L""),
                               ended ? say(L"UseEnded", {}) : others ? say(L"UseOthers", { std::to_wstring(program.Count) }) : program.Count > 1 ? program.Name + L" \x00D7" + std::to_wstring(program.Count) : program.Name };
                each.Depth = depth;
                figures(each, program.Takes);
                if (ended) each.Memory = each.Gpu = L"";
                rows.push_back(each);
            }
        };

        std::vector<std::pair<std::wstring, long long>> named;
        std::map<long long, int> limits;
        for (auto const& [id, use] : shares.Whole)
        {
            auto project = std::find_if(projects.begin(), projects.end(), [&](auto const& each) { return each.Id == id; });
            named.emplace_back(project == projects.end() ? std::wstring() : Central::NameOf(project->Folder, say, true), id);
            if (project != projects.end()) limits[id] = project->CpuLimit;
        }
        std::stable_sort(named.begin(), named.end(), [&](auto const& a, auto const& b) { return before(a.first, b.first); });

        for (auto const& [name, id] : named)
        {
            auto number = std::to_wstring(id), outsideName = L"outside:" + number;
            auto outside = shares.Outside.find(id);
            bool beside = outside != shares.Outside.end(), agents = shares.Projects.contains(id);
            UsageRow row{ UsageRow::Kind::Project, number, name };
            row.Trail = L"project:" + number;
            row.FromStart = agents;
            row.Folds = agents ? number : outsideName;
            row.Open = agents ? !closed.contains(number) : open.contains(outsideName);
            // The limit is for the agents, and says nothing of the rest.
            figures(row, shares.Whole.at(id), beside ? 0 : limits[id]);
            rows.push_back(row);
            if (!row.Open) continue;
            if (!agents)
            {
                if (beside) programs(outside->second, outsideName, 1);
                continue;
            }

            std::vector<std::pair<std::wstring, Usage::Part const*>> parts;
            for (auto const& part : shares.Conversations)
            {
                if (part.Project != id) continue;
                auto known = std::find_if(conversations.begin(), conversations.end(), [&](auto const& each) { return Json::TextOf(each, L"id") == part.Id; });
                auto title = known == conversations.end() ? std::wstring() : Json::TextOf(*known, L"title");
                parts.emplace_back(title.empty() ? say(L"NewConversation", {}) : title, &part);
            }
            std::stable_sort(parts.begin(), parts.end(), [&](auto const& a, auto const& b) { return before(a.first, b.first); });
            if (beside) parts.emplace_back(say(L"UseOutside", {}), &outside->second);
            for (auto const& [title, part] : parts)
            {
                bool is = part->Id.empty();
                UsageRow one{ is ? UsageRow::Kind::Outside : UsageRow::Kind::Conversation, is ? number : part->Id, title };
                one.Depth = 1;
                one.Folds = is ? outsideName : part->Id;
                one.Trail = is ? outsideName : L"conversation:" + part->Id;
                one.Open = open.contains(one.Folds);
                figures(one, part->Takes);
                rows.push_back(one);
                if (one.Open) programs(*part, one.Folds, 2);
            }
        }
        if (shares.Own)
        {
            UsageRow own{ UsageRow::Kind::Own, L"", say(L"UseOwn", {}) };
            own.Trail = L"own";
            figures(own, *shares.Own);
            rows.push_back(own);
        }
        if (shares.Rest)
        {
            UsageRow rest{ UsageRow::Kind::Rest, L"", say(L"UseRest", {}) };
            rest.Folds = L"rest";
            rest.Open = open.contains(L"rest");
            figures(rest, shares.Rest->Takes);
            rows.push_back(rest);
            if (rest.Open) programs(*shares.Rest, L"rest", 1);
        }
        return rows;
    }
}
