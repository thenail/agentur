#pragma once

#include <vector>
#include "Tasks/Backlog.h"

namespace Agentur::Core::Tasks
{
    /// How the tasks that are left depend on each other. The files may say
    /// anything, also that two tasks wait for each other.
    struct Net
    {
        explicit Net(Board const& board);

        /// Those that are understood and not done, in the order of the board.
        std::vector<Task const*> All;
        /// By number in All: what each waits for.
        std::vector<std::vector<size_t>> Needs;
        /// How many steps come before it at least, one after the other.
        std::vector<size_t> Level;
    };
}
