#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include "Agents/Agent.h"
#include "Json.h"

namespace Agentur::Core::Agents::Acp
{
    /// Asks an agent which conversations it has, in every folder. It is a
    /// process of its own, that ends when it has said so.
    class Listing
    {
    public:
        struct Entry
        {
            std::wstring Id, Folder, Title;
            /// When something was last said, in milliseconds since 1970.
            double Time{ 0 };
            bool operator==(Entry const&) const = default;
        };

        explicit Listing(std::function<bool(std::string const&)> send) : m_send(std::move(send)) {}
        void Start();
        void Receive(std::string_view line);
        /// It has answered, or will not.
        bool Done() const { return m_done; }
        /// Whether all of it came.
        bool Whole() const { return m_whole; }
        std::vector<Entry> const& Entries() const { return m_entries; }

    private:
        void Next(std::wstring const& cursor);

        std::function<bool(std::string const&)> m_send;
        std::vector<Entry> m_entries;
        int m_asked{ 0 };
        bool m_done{ false }, m_whole{ false };
    };

    /// The process that has a conversation open, from the name of the file it
    /// marks it with: "inuse.1234.lock". 0 when it is another file.
    unsigned long ProcessIn(std::wstring_view file);
    /// All of Copilot's, from its folder. Only the names are read.
    /// There is one while a turn runs, or a terminal has it open; not while
    /// it is only loaded.
    std::vector<Mark> Marks();
    /// When Copilot last wrote in one.
    double Changed(std::wstring const& session);
}
