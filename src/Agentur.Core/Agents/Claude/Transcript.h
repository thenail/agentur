#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Agents/Claude/Session.h"
#include "Usage/Tokens.h"

/// The files Claude Code keeps its conversations in, one JSON record per line
/// (DESIGN.md section 5). They are only ever read here. Their form is not
/// documented: a record that is not known is passed over, and one file can be
/// over a gigabyte, so none is read whole to be listed or opened.
namespace Agentur::Core::Agents::Claude::Transcript
{
    /// What the list on the left needs to know.
    struct Summary
    {
        std::wstring SessionId;
        std::wstring Folder;
        /// The title Claude Code gave it, or what was first written in it.
        std::wstring Title;
        /// It is Claude Code's own title.
        bool Titled{ false };
        /// When something was last said.
        double Time{ 0 };
        /// How it was used last, for the gauge.
        Chat::Context Context;
    };

    /// Nothing when nobody has said anything in it.
    std::optional<Summary> Summarize(std::wstring const& path);

    long long SizeOf(std::wstring const& path);

    /// A part of a conversation, in whole records.
    struct Page
    {
        /// With the items, and ready for what comes after them.
        std::unique_ptr<Claude::Session> Session;
        long long From{ 0 };
        long long To{ 0 };
    };

    /// At least count items, if there are so many, that end where end is, and
    /// that begin with something the user wrote if one is near.
    Page Before(std::wstring const& path, long long end, int count);

    /// The records from one place to another, into a session that has what
    /// was before them. Returns how far it came: a record being written now
    /// is left for later. With a count it stops when it has so many items.
    /// step: the file is a sub-agent's, and the records are steps under that call.
    long long Read(std::wstring const& path, long long from, long long to, Claude::Session& session, int count = 0, std::wstring const& step = {});

    /// What the sub-agent did that a call in this conversation started, which
    /// is in a file of its own. Nothing when there is none.
    std::vector<Chat::Item> Steps(std::wstring const& path, std::wstring const& call);

    struct Said
    {
        long long At;
        double Time;
        std::wstring Text;
    };

    /// The words the user and the agent have written, without what the tools
    /// did, for the search; files gets the paths of the files changed. From
    /// the end and backwards, until most characters have been read or it is
    /// told to stop.
    void Words(std::wstring const& path, long long from, long long to, size_t most, std::function<bool(Said const&, bool file)> const& each);

    /// What the model's replies between two places took, in their order. A
    /// reply comes once for each of its parts. Returns how far it came, in
    /// whole records and not much at a time: again until it stands still.
    long long Replies(std::wstring const& path, long long from, std::function<void(Usage::Reply)> const& each);

    /// A conversation some Claude Code process has open right now.
    struct Running
    {
        unsigned long Process{ 0 };
        std::wstring SessionId;
    };
    /// From one of the small files in its "sessions" folder.
    std::optional<Running> ParseRunning(std::string_view contents);

    /// A folder that Claude Code made as a copy of a project to work in is
    /// that project's: "X\.claude\worktrees\name" is X.
    std::wstring ProjectOf(std::wstring const& folder);
}
