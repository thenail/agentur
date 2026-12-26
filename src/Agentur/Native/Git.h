#pragma once

#include <string>
#include <vector>

/// Runs the user's own git, unseen (DESIGN.md section 11). It is git that a
/// repository's settings can make start programs: only in folders that the
/// user trusts, and with what can be turned off turned off.
namespace Agentur::Native::Git
{
    struct Output
    {
        /// It ran, and said that it went well.
        bool Ok{ false };
        /// There was more than was asked for.
        bool Cut{ false };
        std::string Text;
        /// What it said was wrong: for the trace, not for the user.
        std::string Error;
        ULONGLONG Took{ 0 };
    };

    /// Whether there is one on this PC. Looks for it, so not on the main
    /// thread, as the rest here.
    bool Here();

    Output Run(std::wstring const& folder, std::vector<std::wstring> const& arguments, DWORD timeout = 60'000, size_t most = 16 * 1024 * 1024);

    /// Ends those that run, and lets no more begin: the process is closing.
    void Stop();
}
