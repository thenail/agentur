#pragma once

#include <string>
#include "Chat/Words.h"
#include "Tasks/Backlog.h"

/// What the pages of tasks are given to draw (DESIGN.md section 8): lines, as the
/// page Chat\list.js has them.
namespace Agentur::Core::Tasks
{
    /// What is left to do in a project: { rows, features? }. A row is
    /// { key, title, dot?, dotText?, end?, dim?, waits?, tools? }; its key is the file, and
    /// `dim` that it cannot be started yet. When the project has features, `rows`
    /// is empty and each feature is a row with `rows` of its own. `tools` are small
    /// buttons { key, sign, text }: here one, to begin with the task or the feature.
    Json::Value Group(Board const& board, Chat::Say const& say);

    /// What is done, the latest first: groups { name, time, features, rows }, one for
    /// each day; time is that of the latest in it. A feature of which nothing is left is one line, on the day it was
    /// finished; the tasks of others say which they are a part of.
    Json::Value History(Board const& board, Chat::Say const& say, double now, std::wstring const& language);

    /// Under the line of a task, when it is opened: { blocks, link? }.
    Json::Value Details(Board const& board, Task const& task, Chat::Say const& say);

    /// All that is left of a feature, one of the board's Milestones, in the order to take it.
    std::wstring MessageForFeature(Board const& board, Task const& feature, Chat::Say const& say);

    /// "Work on FAM-5: Check the dashboard", for the message box.
    std::wstring MessageFor(Task const& task, Chat::Say const& say);
}
