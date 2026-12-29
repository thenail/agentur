#pragma once

#include <string>
#include <vector>

namespace Agentur::Native::Editor
{
    /// Opens a file for the user to read, at a line if there is one: in
    /// Visual Studio Code when it is installed, otherwise Notepad. Never by
    /// the file's own type, which could run it (DESIGN.md section 13).
    ///
    /// place is what an agent wrote: a path, whole or from folder, and maybe
    /// ":line" after it. False when there is no such file.
    bool Open(std::wstring const& place, std::wstring const& folder);

    /// Whether Open would find it. For what nobody has clicked on yet: never
    /// asks another computer.
    bool IsThere(std::wstring const& place, std::wstring const& folder);

    /// The file that Open would open, and the line in it; empty when there is
    /// none.
    std::wstring Find(std::wstring const& place, std::wstring const& folder, std::wstring& line);

    /// A project's folder, in Explorer or in Visual Studio Code.
    bool OpenFolder(std::wstring const& folder);
    bool EditFolder(std::wstring const& folder);
    bool HasEditor();

    /// Runs a program in a terminal window of the user's: Windows Terminal
    /// when it is there, otherwise a plain console.
    bool InTerminal(std::wstring const& program, std::vector<std::wstring> const& arguments, std::wstring const& folder);

    /// Opens a web or mail address in the browser; anything else is refused.
    bool OpenLink(std::wstring const& address);
}
