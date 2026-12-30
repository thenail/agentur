#pragma once

#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// The projects' terminals (DESIGN.md section 8, "Terminals"): a shell in the
/// project's folder, each a row on the left with the terminal on the right.
/// The host runs them in a console nobody sees; the window draws what they
/// write with xterm.js. Nothing of them is stored.
namespace Agentur::Core::Terminal
{
    /// So many open in a project at once.
    inline constexpr int Most = 10;
    /// What is kept of what one has written, for a window that opens it again.
    inline constexpr size_t MostKept = 1024 * 1024;

    /// One among those of all projects: "t12:3", its project and its number there.
    std::wstring IdOf(long long project, int number);
    std::optional<std::pair<long long, int>> FromId(std::wstring const& id);

    /// What a terminal has written, as it came, escapes and all: the latest
    /// MostKept bytes of it, from the start of a line. Places in it are counted
    /// from the first byte it wrote.
    class Kept
    {
    public:
        void Feed(std::string_view bytes);

        /// Where what is kept begins.
        unsigned long long First() const { return m_first; }
        /// After the last byte that ends a character: what follows is not yet whole.
        unsigned long long Whole() const { return m_first + m_bytes.size() - m_open; }
        /// What it wrote from there to Whole, as text. From before First is from First.
        std::wstring From(unsigned long long place) const;

    private:
        std::string m_bytes;
        unsigned long long m_first{ 0 };
        /// Bytes at the end of a character that has not all come.
        size_t m_open{ 0 };
    };

    /// How many bytes at the end are the start of a UTF-8 character still to
    /// be ended.
    size_t Unended(std::string_view bytes);

    /// What a terminal shows, as plain text, for the agents: the screen as the
    /// console draws it, with the cursor moves and erasing that the console
    /// uses, and the lines that have gone up out of it. Colours and the rest
    /// are left out.
    class Screen
    {
    public:
        /// So many lines that have left the screen are kept, and no line is longer.
        static constexpr size_t MostLines = 2000, MostWidth = 1000;

        explicit Screen(int rows = 30, int columns = 120) : m_grid(rows > 0 ? rows : 1), m_columns(columns > 0 ? columns : 1) {}
        void Feed(std::string_view bytes);
        /// The console has another size; lines that no longer fit go up.
        void Resize(int rows, int columns);
        /// The last so many lines, without the empty ones at the end, each
        /// ended by a line break.
        std::wstring Text(size_t lines) const;
        /// Goes up whenever something has changed.
        unsigned long long Changes() const { return m_changes; }

    private:
        void Put(wchar_t c);
        void Down();
        void Escape(wchar_t final, std::wstring const& parameters);
        std::wstring& Row() { return m_grid[m_row]; }

        std::deque<std::wstring> m_gone;
        std::vector<std::wstring> m_grid;
        size_t m_columns;
        int m_row{ 0 };
        size_t m_column{ 0 };
        std::string m_pending;
        /// Inside an escape: 0 none, 1 after ESC, 2 in CSI, 3 in OSC, 4 ESC in OSC.
        int m_in{ 0 };
        std::wstring m_parameters;
        unsigned long long m_changes{ 0 };
    };

    /// A terminal as the agents' tools are told of it (terminals.json): those of
    /// the projects on the left.
    struct Told
    {
        /// The project's.
        std::wstring Folder, Name;
        /// Something runs in it besides its shell.
        bool Busy{ false };
        /// The last request it took, by its token, so that a tool knows which
        /// one is its own.
        std::wstring Took;
        /// Where what it shows is, as plain text.
        std::wstring Log;
        bool operator==(Told const&) const = default;
    };

    /// What a tool asks: "run" a command, in a new one or in the one named,
    /// or "stop" what runs in the one named, as Ctrl+C does.
    struct Request
    {
        std::wstring Folder, What, Name, Command, Token;
    };

    /// Where the host keeps them, in Agentur's own folder.
    std::wstring StatePath(std::wstring const& data);
    std::wstring LogFolder(std::wstring const& data);
    std::wstring RequestPath(std::wstring const& data);
    std::string Write(std::vector<Told> const& all);
    std::vector<Told> Read(std::wstring const& path);
    /// Whole or not at all, for a reader meanwhile.
    bool PutFile(std::wstring const& path, std::string const& bytes);
    /// Those of a folder, as Windows compares folders.
    std::vector<Told> In(std::vector<Told> const& all, std::wstring const& folder);
    bool SameFolder(std::wstring const& a, std::wstring const& b);
    /// Leaves it for the host; false when it could not.
    bool Leave(std::wstring const& inbox, Request const& request);
    /// Those left, oldest first, and takes them away.
    std::vector<Request> Take(std::wstring const& inbox);
}
