#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace Agentur::Core
{
    /// Without the spaces and line breaks at its end. Not by resize(found + 1):
    /// the compiler guards sums that become sizes, so "nothing found" plus one
    /// is not 0 there but the largest number, and an empty text throws.
    void TrimEnd(std::wstring& text);

    /// Cuts what a process writes into lines: both agents' protocols are one
    /// JSON object per line, and a read from a pipe ends anywhere - in the
    /// middle of a line, or of a UTF-8 character.
    class LineSplitter
    {
    public:
        /// A line longer than this is dropped, and reported by Dropped: an
        /// agent gone wrong must not take the host's memory with it. Large,
        /// since a tool result with a picture in it is one line.
        static constexpr size_t DefaultLimit = 64 * 1024 * 1024;

        explicit LineSplitter(size_t limit = DefaultLimit) : m_limit(limit) {}

        /// Calls line for each one completed, without its line ending.
        /// Empty lines are left out.
        void Feed(std::string_view bytes, std::function<void(std::string_view)> const& line);

        /// What came after the last line ending, when the pipe has closed.
        void Finish(std::function<void(std::string_view)> const& line);

        int Dropped() const { return m_dropped; }

    private:
        size_t m_limit;
        std::string m_rest;
        bool m_skipping{ false };
        int m_dropped{ 0 };
    };
}
