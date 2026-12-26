#pragma once

#include <string>
#include <vector>

/// Who may begin when not all may work at once (DESIGN.md section 3).
namespace Agentur::Core::Agents
{
    struct Turn
    {
        std::wstring Conversation;
        /// A turn is running, and does not wait for the user: such a one does
        /// nothing, and must not keep the others from working.
        bool Working{ false };
        /// It has something to send, and can.
        bool Wants{ false };
        /// Since when, in milliseconds since 1970.
        double Since{ 0 };
    };

    /// Those that may begin now, the one that has waited longest first.
    std::vector<std::wstring> Next(std::vector<Turn> const& all, int most);
}
