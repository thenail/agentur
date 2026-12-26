#include "pch.h"
#include "Ui/UsageRows.h"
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

        std::vector<std::pair<std::wstring, long long>> named;
        std::map<long long, int> limits;
        for (auto const& [id, use] : shares.Projects)
        {
            auto project = std::find_if(projects.begin(), projects.end(), [&](auto const& each) { return each.Id == id; });
            named.emplace_back(project == projects.end() ? std::wstring() : Chat::FileName(project->Folder), id);
            if (project != projects.end()) limits[id] = project->CpuLimit;
        }
        std::stable_sort(named.begin(), named.end(), [&](auto const& a, auto const& b) { return before(a.first, b.first); });

        for (auto const& [name, id] : named)
        {
            UsageRow row{ UsageRow::Kind::Project, std::to_wstring(id), name };
            row.Open = !closed.contains(row.Id);
            figures(row, shares.Projects.at(id), limits[id]);
            rows.push_back(row);
            if (!row.Open) continue;

            std::vector<std::pair<std::wstring, Usage::Part const*>> parts;
            for (auto const& part : shares.Conversations)
            {
                if (part.Project != id) continue;
                auto known = std::find_if(conversations.begin(), conversations.end(), [&](auto const& each) { return Json::TextOf(each, L"id") == part.Id; });
                auto title = known == conversations.end() ? std::wstring() : Json::TextOf(*known, L"title");
                parts.emplace_back(title.empty() ? say(L"NewConversation", {}) : title, &part);
            }
            std::stable_sort(parts.begin(), parts.end(), [&](auto const& a, auto const& b) { return before(a.first, b.first); });
            for (auto const& [title, part] : parts)
            {
                UsageRow one{ UsageRow::Kind::Conversation, part->Id, title };
                one.Open = open.contains(part->Id);
                figures(one, part->Takes);
                rows.push_back(one);
                if (!one.Open) continue;
                for (auto const& program : part->Programs)
                {
                    UsageRow each{ UsageRow::Kind::Program, part->Id + L"|" + program.Name,
                                   program.Name.empty() ? say(L"UseEnded", {}) : program.Count > 1 ? program.Name + L" \x00D7" + std::to_wstring(program.Count) : program.Name };
                    figures(each, program.Takes);
                    if (program.Name.empty()) each.Memory = each.Gpu = L"";
                    rows.push_back(each);
                }
            }
        }
        if (shares.Own)
        {
            UsageRow own{ UsageRow::Kind::Own, L"", L"Agentur" };
            figures(own, *shares.Own);
            rows.push_back(own);
        }
        return rows;
    }
}
