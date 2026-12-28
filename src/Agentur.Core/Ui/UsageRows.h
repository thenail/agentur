#pragma once

#include <set>
#include <string>
#include <vector>
#include "Ui/MainModel.h"
#include "Usage/Meter.h"

namespace Agentur::Core::Ui
{
    /// A line of the resource use page.
    struct UsageRow
    {
        enum class Kind { Project, Conversation, Outside, Program, Own, Rest };
        Kind Is{ Kind::Own };
        /// The conversation's id or the project's number; for a program, that
        /// of what it is under and its name.
        std::wstring Id;
        std::wstring Title;
        std::wstring Cpu, Memory, Gpu;
        /// 0 for a project, and one more for each it is under.
        int Depth{ 0 };
        bool Open{ false };
        /// What is folded in and out by it: a name in open, or in closed when
        /// it is open from the start. Empty when there is nothing below.
        std::wstring Folds;
        bool FromStart{ false };
        /// The name of its trail (Usage::Shares::Each).
        std::wstring Trail;
        /// What Narrator says.
        std::wstring Spoken;
        bool operator==(UsageRow const&) const = default;
    };

    /// By name, so that they stand still under the pointer. closed: projects
    /// whose conversations are folded away; open: what else has its programs
    /// shown. A project that only runs outside Agentur has them right below.
    std::vector<UsageRow> UsageRows(Usage::Shares const& shares, std::vector<Project> const& projects, std::vector<Json::Value> const& conversations,
                                    std::set<std::wstring> const& closed, std::set<std::wstring> const& open, Chat::Say const& say);
}
