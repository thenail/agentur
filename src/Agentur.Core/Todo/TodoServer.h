#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Todo/TodoList.h"

/// The tools by which an agent keeps the to-do list, over the Model Context
/// Protocol: a JSON-RPC message on each line, in and out. Its texts are for the
/// agent and are not translated.
namespace Agentur::Core::Todo
{
    /// What the agents call it: "mcp__agentur-todo__add".
    inline constexpr wchar_t ServerName[] = L"agentur-todo";

    /// As both agents take it: { mcpServers: { agentur-todo: { ... } } }, with
    /// more servers beside it: { name: { ... } }.
    std::wstring ServerSettings(std::wstring const& program, std::wstring const& project, Json::Value const& more = {});

    /// The project's own documents about how it reaches those who use it, by
    /// their names: "docs\\RELEASE_GUIDE.md". A few, from the top folders.
    std::vector<std::wstring> ReleaseDocuments(std::wstring const& project);

    /// How the list is kept, for an agent that does not pass on what a server
    /// says of itself but reads instructions from a folder. Writes them there.
    /// The same for every project.
    bool WriteRules(std::wstring const& folder);

    class Server
    {
    public:
        explicit Server(std::wstring project) : m_file(project), m_project(std::move(project)) {}

        /// What to answer; nothing for what is only told.
        std::optional<std::string> Answer(std::string_view line);

    private:
        /// A text for the agent, and whether it went wrong.
        std::pair<std::wstring, bool> Call(std::wstring const& tool, Json::Value const& given);

        File m_file;
        std::wstring m_project;
    };
}
