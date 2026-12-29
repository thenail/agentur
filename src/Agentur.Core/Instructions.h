#pragma once

#include <string>
#include <vector>

/// What an agent is told in a project besides what the user says: the
/// instruction files it reads there, and what the user has given Agentur for
/// the project (DESIGN.md section 5, "What the agents read").
namespace Agentur::Core::Instructions
{
    /// A file of instructions that is there.
    struct File
    {
        std::wstring Path;
        /// Agents::Agent::Id of those that read it, in the order of Agents::All.
        std::vector<std::wstring> Agents;
        /// In the user's own folder, so read in every project.
        bool Everywhere{ false };
        bool operator==(File const&) const = default;
    };

    /// Those in the folder and in the user's own, home, as each agent's
    /// documentation names them; claude is Claude Code's own folder. Those in
    /// folders above it, and what a file takes in from others, are not
    /// looked for.
    std::vector<File> In(std::wstring const& folder, std::wstring const& home, std::wstring const& claude);
    /// The user's own folder, and Claude Code's, which CLAUDE_CONFIG_DIR can
    /// put elsewhere.
    std::wstring Home();
    std::wstring ClaudeHome(std::wstring const& home);

    /// What an agent is told of the user's own instructions for the project,
    /// or nothing when there are none.
    std::wstring About(std::wstring const& own);
    /// The same for an agent that reads instructions from a folder: writes
    /// them there, or takes them away when there are none. False when they
    /// could not be written.
    bool WriteRules(std::wstring const& folder, std::wstring const& about);

    /// The folders a project's agents may also read, as the store keeps them.
    std::wstring Join(std::vector<std::wstring> const& folders);
    std::vector<std::wstring> Split(std::wstring const& text);
}
