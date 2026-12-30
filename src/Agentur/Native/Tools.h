#pragma once

#include <optional>
#include <string>
#include <vector>

/// Finding the command-line tools the user has installed (DESIGN.md
/// section 12).
namespace Agentur::Native::Tools
{
    struct Tool
    {
        std::wstring Path;
        std::wstring Version;
    };

    /// Looks in PATH as the registry has it now - a tool installed since the
    /// host started is found too - then in the tools' usual folders. Only one
    /// that answers --version with a version counts. Runs programs, so not
    /// on the main thread.
    /// chosen: where the user says it is, looked at first.
    std::optional<Tool> Find(std::wstring const& program, std::vector<std::wstring> const& usual, std::wstring const& chosen = {});

    /// What a program writes and then ends, or nothing if that takes longer
    /// than seconds.
    std::optional<std::string> Output(std::wstring const& program, std::vector<std::wstring> const& arguments, unsigned seconds = 15);
}
