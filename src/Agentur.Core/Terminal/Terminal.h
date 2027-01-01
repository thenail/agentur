#pragma once

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// The projects' terminals (DESIGN.md section 8, "Terminals"): a shell in the
/// project's folder, each a row on the left with the terminal on the right.
/// The host runs them in a console nobody sees; the window draws what they
/// write with xterm.js. They are saved as conversations are (Store::TerminalRecord).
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

        /// What comes after this is for a console of this size. One that gets
        /// another size draws its screen again, as many lines as it then has:
        /// played again at a lower size, they would go up and stand there twice.
        void Size(int columns, int rows);
        /// What was written while it had one size; 0 is not known.
        struct Piece
        {
            int Columns{ 0 }, Rows{ 0 };
            std::wstring Text;
            bool operator==(Piece const&) const = default;
        };
        /// What it wrote from there to Whole, by the sizes it was written for;
        /// the last has the size it has now, also when nothing was written at it.
        std::vector<Piece> Pieces(unsigned long long place = 0) const;

    private:
        struct Sized
        {
            unsigned long long Place;
            int Columns, Rows;
        };
        /// From where on each size was; only the first may be from before m_first.
        std::vector<Sized> m_sizes;
        std::string m_bytes;
        unsigned long long m_first{ 0 };
        /// Bytes at the end of a character that has not all come.
        size_t m_open{ 0 };
    };

    /// How many bytes at the end are the start of a UTF-8 character still to
    /// be ended.
    size_t Unended(std::string_view bytes);

    /// A command that ran in a terminal, as its shell told (Integration).
    struct Run
    {
        /// Counted from 1 in the terminal.
        unsigned long long Number{ 0 };
        std::wstring Command, Folder;
        /// What it wrote, as plain text, the end of it when it was long.
        std::wstring Output;
        /// Its exit code once it has ended; 0 is that it went well.
        std::optional<int> Exit;
        bool operator==(Run const&) const = default;
    };

    /// What makes PowerShell tell where its prompt and each command begin and
    /// end, with the command, its exit code and the folder, as VS Code and
    /// Windows Terminal have it (shell integration): OSC 133 A, B, C and D,
    /// OSC 633 E and OSC 9;9, which the terminal shows nothing of. It keeps
    /// the prompt that one has, and is to be run after one's profile.
    ///
    /// The box under the terminal is where one types, so it also gives the box
    /// what the prompt had. With AGENTUR_TERMINAL set to the start of a path
    /// (KeysPath), two keys nobody presses do it: F12,e (KeyComplete) reads
    /// what is to be completed from .ask, writes what PowerShell's own
    /// completion says to .done and tells so with OSC 633;AgenturDone, and
    /// F12,f (KeyRun) runs what is in .line, as if it had been typed; and F12,g
    /// (KeySay) writes what is in .say over the prompt (Spoken). What is in .past
    /// (Screen::Painted) it writes before its first prompt, so that the console
    /// has it as its own. Once
    /// they are there, .shell has where the history is and the names of its
    /// aliases and functions.
    std::wstring Integration();
    /// The text of an OSC 633 or 9;9 as the shell gave it: \x3b and the like
    /// as they stand for.
    std::wstring Unescaped(std::wstring_view text);

    /// What a terminal shows, as plain text, for the agents: the screen as the
    /// console draws it, with the cursor moves and erasing that the console
    /// uses, and the lines that have gone up out of it. The colours are only
    /// in Painted, which is what is saved. With Integration, also the commands
    /// that ran in it.
    class Screen
    {
    public:
        /// So many lines that have left the screen are kept, and no line is longer.
        static constexpr size_t MostLines = 2000, MostWidth = 1000;
        /// So many of the latest commands are kept, and of each so much of what it wrote.
        static constexpr size_t MostRuns = 20, MostOutput = 16000;

        explicit Screen(int rows = 30, int columns = 120) : m_grid(rows > 0 ? rows : 1), m_columns(columns > 0 ? columns : 1) {}
        void Feed(std::string_view bytes);
        /// The console has another size; lines that no longer fit go up.
        void Resize(int rows, int columns);
        /// The last so many lines, without the empty ones at the end, each
        /// ended by a line break.
        std::wstring Text(size_t lines) const;
        /// All that it has kept, with its colours, as a terminal can be given it
        /// again at any size; without the prompt at which the shell waits.
        std::wstring Painted() const;
        /// Goes up whenever something has changed.
        unsigned long long Changes() const { return m_changes; }

        /// Its shell tells where commands begin and end.
        bool Integrated() const { return m_integrated; }
        /// The shell waits at its prompt, as far as it has told.
        bool Waits() const { return m_integrated && !m_running; }
        /// The folder the shell is in, as it last told; empty before.
        std::wstring const& Folder() const { return m_folder; }
        /// The latest commands, oldest first; the last may still run.
        std::deque<Run> const& Runs() const { return m_runs; }
        /// What the command that runs has written so far.
        std::wstring Writes() const { return m_running ? LinesFrom(m_runStart) : std::wstring(); }
        /// A program has the whole screen, such as an editor.
        bool Alternate() const { return m_alternate; }
        /// How many times the shell has answered what Tab in the box asked (Integration).
        unsigned long long Answers() const { return m_answers; }

    private:
        /// A line with how each of its characters looks, a place in m_looks.
        struct Line
        {
            std::wstring Text;
            std::vector<unsigned short> Looks;
            size_t size() const { return Text.size(); }
            void clear() { resize(0); }
            void resize(size_t to) { Text.resize(to, L' '); Looks.resize(to); }
            void Set(size_t at, wchar_t c, unsigned short look);
            void Blank(size_t at, size_t count);
            void Erase(size_t at, size_t count);
            void Insert(size_t at, size_t count);
            /// Without the empty end; what has a colour is not empty.
            Line Trimmed() &&;
        };
        void Put(wchar_t c);
        /// A colour or the like, as CSI m gives it.
        void Dress(std::vector<int> const& numbers);
        void Down();
        void Escape(wchar_t final, std::wstring const& parameters);
        void Osc(std::wstring const& text);
        /// A line that leaves the screen at the top.
        void GoUp(Line line);
        /// Lines counted from the first that it showed.
        unsigned long long LineNow() const { return m_goneAll + m_row; }
        std::wstring LinesFrom(unsigned long long line) const;
        Line& Row() { return m_grid[m_row]; }

        std::deque<Line> m_gone;
        /// The looks there have been, as the numbers of a CSI m; the first is none.
        std::vector<std::wstring> m_looks{ std::wstring() };
        std::map<std::wstring, unsigned short> m_lookOf{ { std::wstring(), static_cast<unsigned short>(0) } };
        unsigned short m_look{ 0 };
        unsigned m_marks{ 0 };
        std::wstring m_ink, m_paper;
        /// Where the prompt began, and how many lines it has above the cursor. One
        /// that is written again (Integration, F12,g) has as many as before: its
        /// mark can come before the cursor has moved there.
        unsigned long long m_promptAt{ 0 }, m_promptLines{ 0 };
        bool m_promptAgain{ false };
        unsigned long long m_goneAll{ 0 };
        std::wstring m_osc;
        bool m_integrated{ false }, m_running{ false }, m_alternate{ false };
        std::wstring m_folder, m_command;
        std::deque<Run> m_runs;
        unsigned long long m_runStart{ 0 }, m_numbers{ 0 }, m_answers{ 0 };
        std::vector<Line> m_grid;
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
        /// Its latest commands, a line each (Summary): empty when its shell
        /// does not tell (Integration).
        std::wstring Commands;
        /// The conversation that belongs to it, if one does: its agent is told so.
        std::wstring Conversation;
        /// What the user sees it as, when that is not its name (TitleOf).
        std::wstring Title;
        bool operator==(Told const&) const = default;
    };

    inline constexpr char KeyComplete[] = "\x1b[24~e", KeyRun[] = "\x1b[24~f", KeySay[] = "\x1b[24~g";
    std::wstring KeysPath(std::wstring const& data);

    /// What the page's terminal itself answers a program that asks, such as
    /// where the cursor is: nobody has typed it.
    bool IsAnswer(std::string_view typed);

    /// What is written in the box under a terminal is a command for its shell,
    /// not words for the agent: "!" before it says so, "?" at its end says
    /// not; otherwise as it begins (a path, a Verb-Noun, a known program, or
    /// one that known says is there, in lower case) and unless what follows
    /// reads as a sentence. A name that is also a common word (find, sort) is
    /// one with something only commands have after it. Decided here, on the PC.
    bool LooksLikeCommand(std::wstring const& text, std::function<bool(std::wstring const&)> const& known = {});

    /// One of the Command Prompt's own that shows or does something by itself
    /// (dir, copy, ipconfig), so that it can run in another terminal while
    /// something runs in this one; not cd, set or cls, which are of the shell.
    bool RunsAnywhere(std::wstring const& text);
    /// A command as the Command Prompt has it, for PowerShell, which knows
    /// "dir" but not "dir /s", "ver" or "echo %PATH%": those go through cmd.
    /// "cd /d" and "set A=b" are of the shell itself, and become PowerShell's.
    /// Anything else is as it was.
    std::wstring ForPowerShell(std::wstring const& text);

    /// The latest so many commands in PSReadLine's history file, oldest first
    /// and each once, at its latest. One of several lines has ` at their ends.
    std::vector<std::wstring> HistoryOf(std::wstring_view file, size_t most = 1000);
    /// The latest of them that begins with what is written, as PSReadLine
    /// suggests it; empty when none goes on from there.
    std::wstring Suggestion(std::vector<std::wstring> const& history, std::wstring_view written);

    /// Whether a command that ended with this exit code failed: not when it
    /// went well, nor when Ctrl+C stopped it (Windows' code for that, and 130
    /// as programs from Unix have it).
    bool WentWrong(int exit);

    /// What the agent of a terminal said, for Spoken: its
    /// Markdown as plain words on one line, and no more than fits there.
    std::wstring Said(std::wstring const& markdown, size_t most = 400);
    /// What the user asked the agent of a terminal, or what it answered, as it
    /// stands in the terminal among the commands: with colours, each line
    /// ended, and none of the control characters that were in it. Empty for
    /// nothing.
    /// agent: its name, which stands before what it says, with a bar at each
    /// line and all in the accent's colour; empty for the user's words, which
    /// are white on that colour.
    /// A command as a name of a few words: "npm run dev", "node" for one with
    /// its script in it, without flags and paths; empty for what only looks
    /// around or sets something (dir, cd, Get-ChildItem), which names nothing.
    std::wstring ShortCommand(std::wstring const& command);
    /// ":3000", when a server wrote that it is at localhost:3000: short, as the
    /// left side has little room.
    std::wstring Address(std::wstring const& output);
    /// What a terminal is called after: the command that runs in it, with its
    /// address; or else the last that did, or what the user asked its agent;
    /// empty when there is none of these.
    std::wstring TitleOf(std::deque<Run> const& runs, std::wstring const& address, std::wstring const& asked);
    std::wstring Spoken(std::wstring const& text, std::wstring const& agent = {});

    /// The latest so many commands, a line each, newest last: number, exit
    /// code or that it runs, folder and command.
    std::wstring Summary(std::deque<Run> const& runs, size_t most = 8);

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
