#pragma once

#include "Chat/Item.h"
#include "Chat/Words.h"
#include "Render/Diff.h"

namespace Agentur::Core::Chat
{
    /// What an agent and its program are called in what the user reads.
    struct Names
    {
        std::wstring Agent; // "Claude Agent"
        std::wstring Tool;  // "Claude Code"
    };

    struct Setting
    {
        Chat::Say Say;
        /// The conversation's folder: files in it are named from there.
        std::wstring Folder;
        Chat::Names Names;
        /// Commands and changes show the beginning of what is in them, each on
        /// a line of its own, and thoughts how long they took (DESIGN.md
        /// section 8, "Commands").
        bool Details{ false };
    };

    /// What the chat page is given to draw for an item: the line it takes, and
    /// what is seen when it is opened. Every item goes through here, and there
    /// is no way out of it for an agent's own message: a kind with no wording
    /// comes out written out as fields (DESIGN.md section 8).
    ///
    /// The blocks, by "t": html (from Markdown), text, label, code, output,
    /// diff, fields, list, table, links, image.
    Json::Value Describe(Item const& item, Setting const& setting);

    /// Whether the tool runs a command, which it has as "command".
    /// Whether a sub-agent's words are the answer that its call shows.
    bool IsAnswerOf(Item const& call, Item const& words);
    bool IsCommand(std::wstring_view tool);

    /// A request still open that asks whether a tool may run: not a
    /// question, a plan or a form, which only the user can answer.
    bool IsOpenPermission(Item const& item);

    /// Tools whose calls are not shown: the agent keeping house, and those
    /// that a card of their own stands for.
    bool IsHidden(std::wstring_view tool);

    /// The change itself where the agent reports it, with its line numbers;
    /// before that, from what it asked to put for what.
    std::vector<Render::DiffRow> ChangeOf(std::wstring_view tool, Json::Value const& input, Json::Value const& output);

    /// The file that a call changed, or empty when it changes none.
    std::wstring ChangedFile(Item const& item);

    /// The error that a conversation ended with, when another try may help:
    /// its id, or empty.
    std::wstring CanRetry(std::vector<Item const*> const& items);

    /// The one file among those that the agent has read or changed that a
    /// name stands for, such as "chat.js" or "Chat/chat.js:12"; with the line,
    /// if there is one. Empty when there is none, or several.
    std::wstring FileCalled(std::vector<Item const*> const& items, std::wstring_view name);

    /// Lines as the page draws them, in the colours of the file's language.
    Json::Value DiffBlock(std::vector<Render::DiffRow> const& rows, std::wstring_view path);
}
