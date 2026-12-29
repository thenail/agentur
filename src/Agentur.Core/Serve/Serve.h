#pragma once

#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "Json.h"

/// A project's servers (DESIGN.md section 8, "Servers"): commands that keep
/// running while one works in it, such as a dev server or a watcher, each a
/// row on the left with what it writes on the right. What they are is kept
/// with the project; what they write only in the host's memory.
namespace Agentur::Core::Serve
{
    /// So many in a project, and no longer names and commands.
    inline constexpr size_t Most = 10, MostName = 40, MostCommand = 2000;
    /// What is kept of the output.
    inline constexpr size_t MostLines = 2000, MostLine = 4000;

    struct Server
    {
        std::wstring Name, Command;
        bool operator==(Server const&) const = default;
    };

    /// As the store keeps them, and as the host and the window tell them each other.
    Json::Value ToJson(std::vector<Server> const& servers);
    /// Those without a name or a command are left out, and so are the second
    /// of a name and those after Most.
    std::vector<Server> FromJson(Json::Value const* value);
    std::wstring Join(std::vector<Server> const& servers);
    std::vector<Server> Split(std::wstring const& text);

    /// One among those of all projects: "s12:dev".
    std::wstring IdOf(long long project, std::wstring const& name);
    /// The project and the name in an id; nothing when it is not one.
    std::optional<std::pair<long long, std::wstring>> FromId(std::wstring const& id);

    /// The name, or with a number after it when the project has one already.
    std::wstring FreeName(std::vector<Server> const& there, std::wstring const& wanted);

    /// The commands a folder suggests: scripts in package.json run with the
    /// package manager that its lock file names, and the tasks of
    /// .vscode\tasks.json that keep running. Those already there are left out.
    std::vector<Server> Suggest(std::wstring const& folder, std::vector<Server> const& there = {});
    /// Comments and commas before a closing bracket out, as VS Code allows
    /// them in its files.
    std::wstring WithoutComments(std::wstring_view text);

    /// An address on this PC that a line names, as a browser opens it:
    /// 0.0.0.0 and 127.0.0.1 are localhost. Empty when there is none.
    std::wstring FindUrl(std::wstring_view text);

    /// A server as the agents' tools are told of it (servers.json): those of
    /// the projects on the left, stopped ones too.
    struct Told
    {
        /// The project's.
        std::wstring Folder, Name, Command;
        /// "running", "stopped", "ended" or "failed".
        std::wstring State, Url;
        long long Code{ 0 };
        /// Counts its starts, so that a tool sees that it has started again.
        long long Starts{ 0 };
        /// Where its latest output is, without looks.
        std::wstring Log;
        bool operator==(Told const&) const = default;
    };
    /// What a tool asks of one: "start", "stop" or "restart".
    struct Request
    {
        std::wstring Folder, Name, What;
        /// For "add": an agent's new one, which the user has let it add.
        std::wstring Command;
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
    /// Leaves it for the host; false when it could not.
    bool Leave(std::wstring const& inbox, Request const& request);
    /// Those left, oldest first, and takes them away.
    std::vector<Request> Take(std::wstring const& inbox);

    /// A piece of a line, and how it looks: "f1 b" is colour 1 and bold. Only
    /// the 16 colours of a console (f and g for the background), b, d, i and u.
    struct Part
    {
        std::wstring Text, Look;
        bool operator==(Part const&) const = default;
    };

    struct Line
    {
        std::vector<Part> Parts;
        std::wstring Plain() const;
        /// A text when it has no looks, or [[text, look], ...].
        Json::Value ToJson() const;
        bool operator==(Line const&) const = default;
    };

    /// What a server writes, its errors with it, as bytes come: UTF-8, or the
    /// console's code page where that is not. Escapes for colours are kept as
    /// looks and all others left out; a carriage return begins the line again.
    class Output
    {
    public:
        void Feed(std::string_view bytes);
        /// A line the user has sent it, after what it has written of the line
        /// it is on, as a console would show it; what it writes next is on the
        /// line below. Its look is "in".
        void Typed(std::wstring const& text);
        /// For a new start: what was there before goes.
        void Clear();

        /// The number of the first line kept; they are counted from the start.
        size_t First() const { return m_first; }
        /// Those kept, and the one still being written last.
        size_t Count() const { return m_lines.size() + (m_open.Parts.empty() ? 0 : 1); }
        /// The number after the last line that has ended: the one being
        /// written may still change.
        size_t Ended() const { return m_first + m_lines.size(); }
        std::vector<Line> From(size_t number) const;
        /// The last so many, without looks.
        std::wstring Text(size_t lines) const;
        /// The first address it has named since it started.
        std::wstring const& Url() const { return m_url; }
        /// Goes up whenever something has changed.
        unsigned long long Changes() const { return m_changes; }

    private:
        struct Look
        {
            int Colour{ -1 }, Ground{ -1 };
            bool Bold{ false }, Dim{ false }, Italic{ false }, Under{ false };
            std::wstring Text() const;
        };
        Line Parse(std::string_view bytes, Look& look);
        void End(std::string_view bytes);

        std::deque<Line> m_lines;
        Line m_open;
        std::string m_pending;
        Look m_look;
        size_t m_first{ 0 };
        std::wstring m_url;
        unsigned long long m_changes{ 0 };
    };
}
