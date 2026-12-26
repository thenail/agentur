#pragma once

#include <string>
#include <string_view>
#include <vector>

/// "/" and "@" in the message box (DESIGN.md section 8): what is being
/// written, what it may be, and the text when one has been chosen.
namespace Agentur::Core::Chat
{
    /// A command of the agent's.
    struct Command
    {
        std::wstring Name;
        std::wstring Description;
        /// What comes after it: "<file>".
        std::wstring Hint;
        bool operator==(Command const&) const = default;
    };

    struct Writing
    {
        enum class Kind { Nothing, Command, File };
        Kind Is{ Kind::Nothing };
        /// From the sign, which is not in Query, to the caret.
        size_t From{ 0 }, To{ 0 };
        std::wstring Query;
    };

    /// A command is only one at the very beginning. "a@b" is no file.
    Writing WritingAt(std::wstring_view text, size_t caret);

    /// By name first, those that begin with it before those that hold it.
    std::vector<Command> FindCommands(std::vector<Command> const& all, std::wstring_view query, size_t most = 50);
    /// files: paths in the project, with "/". The best first: by the file's
    /// own name, then anywhere in the path, then with its letters in order.
    std::vector<std::wstring> FindFiles(std::vector<std::wstring> const& files, std::wstring_view query, size_t most = 20);

    struct Written
    {
        std::wstring Text;
        size_t Caret{ 0 };
    };
    /// The text with the chosen one in it, ready to go on writing.
    Written Choose(std::wstring_view text, Writing const& at, std::wstring_view chosen);
}
