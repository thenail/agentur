#pragma once

#include <string>
#include <vector>
#include "Chat/Describe.h"

namespace Agentur::Core::Chat
{
    /// A conversation as the first message of another one, with another agent
    /// (DESIGN.md section 5). What was said, and which files were changed;
    /// not what the tools wrote, which is long and still in the folder.
    class HandOver
    {
    public:
        /// The most it is, about: for the user to read through and change.
        static constexpr size_t Most = 12'000;

        /// The items in their order, some at a time.
        void Take(std::vector<Item> const& items);

        /// Empty when nothing has been said.
        std::wstring Text(Setting const& setting) const;

    private:
        struct Turn
        {
            std::wstring Asked;
            /// The last thing the agent said: the rest is on the way there.
            std::wstring Answered;
        };
        std::vector<Turn> m_turns;
        std::vector<std::wstring> m_files;
    };
}
