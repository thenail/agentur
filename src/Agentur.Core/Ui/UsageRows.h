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
        enum class Kind { Project, Conversation, Program, Own };
        Kind Is{ Kind::Own };
        /// The conversation's id or the project's number; for a program, that
        /// of its conversation and its name.
        std::wstring Id;
        std::wstring Title;
        std::wstring Cpu, Memory, Gpu;
        bool Open{ false };
        /// What Narrator says.
        std::wstring Spoken;
        bool operator==(UsageRow const&) const = default;
    };

    /// By name, so that they stand still under the pointer. closed: projects
    /// whose conversations are folded away; open: conversations whose
    /// programs are shown.
    std::vector<UsageRow> UsageRows(Usage::Shares const& shares, std::vector<Project> const& projects, std::vector<Json::Value> const& conversations,
                                    std::set<std::wstring> const& closed, std::set<std::wstring> const& open, Chat::Say const& say);
}
