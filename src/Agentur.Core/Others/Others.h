#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Json.h"
#include "Serve/Serve.h"

/// The conversations that work in the same folder at the same time (DESIGN.md
/// section 5, "Several in one folder"). The host writes which work where to a
/// file, and the agents read it with the tools of a server of their own; what
/// one sends another goes through a folder that the host empties. Texts for
/// the agents are not translated.
namespace Agentur::Core::Others
{
    /// What the agents call it: "mcp__agentur-others__list".
    inline constexpr wchar_t ServerName[] = L"agentur-others";
    /// The one tool that the agents ask the user about, as they ask before a
    /// command: a server runs whatever it is given. The others they may call
    /// without asking.
    inline constexpr wchar_t AskedTool[] = L"add_server";
    std::vector<std::wstring> FreeTools();

    /// A conversation at work, as the others are told of it.
    struct Working
    {
        std::wstring Id, Title, Agent, Folder;
        /// "working", "waiting for the user", "queued" or "in the background".
        std::wstring State;
        /// Those it has changed since its agent last started, within the
        /// folder as they are named there; others with their whole path.
        std::vector<std::wstring> Files;
        bool operator==(Working const&) const = default;
    };

    /// One conversation's message to another.
    struct Sent
    {
        std::wstring From, To, Text;
    };

    /// Where the host keeps them, in Agentur's own folder.
    std::wstring StatePath(std::wstring const& data);
    std::wstring InboxPath(std::wstring const& data);

    std::string Write(std::vector<Working> const& all);
    std::vector<Working> Read(std::wstring const& path);
    /// For one in the folder: the others there.
    std::vector<Working> In(std::vector<Working> const& all, std::wstring const& folder, std::wstring const& self);

    /// Leaves a message for the host to take; false when it could not.
    bool Leave(std::wstring const& inbox, Sent const& sent);
    /// Those left, oldest first, and takes them away.
    std::vector<Sent> Take(std::wstring const& inbox);

    /// As the one it is for reads it.
    std::wstring Delivered(Sent const& sent, Working const& from);
    /// Tells one at work that another has begun in its folder.
    std::wstring Begun(Working const& other);

    /// As both agents take it, to go with the others in { mcpServers }.
    Json::Value ServerEntry(std::wstring const& program, std::wstring const& data, std::wstring const& conversation, std::wstring const& folder);

    /// For an agent that does not pass on what a server says of itself but
    /// reads instructions from a folder. Writes them there.
    bool WriteRules(std::wstring const& folder);

    class Server
    {
    public:
        Server(std::wstring data, std::wstring conversation, std::wstring folder)
            : m_data(std::move(data)), m_self(std::move(conversation)), m_folder(std::move(folder)) {}

        /// What to answer; nothing for what is only told.
        std::optional<std::string> Answer(std::string_view line);

    private:
        std::pair<std::wstring, bool> Call(std::wstring const& tool, Json::Value const& given);
        std::vector<Working> Others() const;
        /// The project's servers (Serve.h), when this is its own folder.
        std::vector<Serve::Told> Servers() const;
        std::pair<std::wstring, bool> Serving(std::wstring const& tool, Json::Value const& given);
        std::pair<std::wstring, bool> Adding(std::vector<Serve::Told> const& all, std::wstring const& name, std::wstring const& command);

        std::wstring m_data, m_self, m_folder;
    };
}
