#pragma once

#include <string>
#include <vector>
#include "Chat/Item.h"
#include "Chat/Describe.h"
#include "Chat/Words.h"
#include "Git/Git.h"

/// What the Changes page is given to draw (DESIGN.md section 11): all words
/// are made here, as Describe does for the chat.
namespace Agentur::Core::Git
{
    /// "3 files", for the left side and the headings.
    std::wstring FilesText(int count, Chat::Say const& say);

    /// "2 commits to push · 1 to pull"; empty when there are none.
    std::wstring SyncText(Status const& status, Chat::Say const& say);

    /// A row for each file, and "summary" and "size" for all of them. total:
    /// how many there are when these are only the first. within: the
    /// project's place in the repository, "src/app/", which is left out.
    Json::Value FileRows(std::vector<File> const& files, int total, std::wstring_view within, Chat::Say const& say);

    Json::Value CommitRows(std::vector<Commit> const& commits, double now, Chat::Say const& say, std::wstring const& language);

    /// The branches here whose commits can be shown instead, as [{ id, text }]:
    /// the one checked out first, with the id "", then the others, with how
    /// many commits they would bring if merged. Empty when there is no other.
    Json::Value BranchChoices(std::vector<Branch> const& branches, std::wstring const& current, Chat::Say const& say);

    /// No more rows than this of a file that is opened whole.
    constexpr size_t MostWhole = 20000;

    /// The blocks for a file that is opened, from what `git diff` wrote.
    /// whole: it has every line, so more of them are taken.
    Json::Value DiffBlocks(std::wstring_view diff, std::wstring_view path, Chat::Say const& say, bool whole = false);
    /// For one that git does not know yet: all of it is new.
    Json::Value NewFileBlocks(std::wstring_view text, std::wstring_view path, Chat::Say const& say, bool whole = false);
    /// For one that has not changed: each line as it is, with its number.
    Json::Value FileBlocks(std::wstring_view text, std::wstring_view path, Chat::Say const& say);
    /// For what is not text; a size of -1 is none.
    Json::Value SizeBlocks(long long before, long long after, Chat::Say const& say);

    /// A file as the agent has said that it changed it.
    struct Edited
    {
        std::wstring Path;
        bool New{ false };
        int Added{ 0 }, Removed{ 0 };
    };
    /// Adds the changes among the items.
    void TakeEdits(std::vector<Edited>& edits, std::vector<Chat::Item> const& items);
    /// Each change made to the file, in order.
    void TakeEditBlocks(Json::Value& blocks, std::vector<Chat::Item> const& items, std::wstring_view path);
    /// Rows like FileRows'. Files outside the folder keep their whole path.
    Json::Value EditRows(std::vector<Edited> const& edits, std::wstring_view folder, Chat::Say const& say);

    /// What each turn changed, for a line at its end (DESIGN.md section 8,
    /// "Changes of a turn"): [{ id, before, line, added, removed, files:
    /// [{ name, where, path, added, removed, members }] }]. "before" is the
    /// user's next message, or empty for the last turn. Items are in their
    /// order; from is whether the first of them begins the conversation, and
    /// over whether the last turn is.
    Json::Value TurnChanges(std::vector<Chat::Item const*> const& items, bool from, bool over, Chat::Setting const& setting);
}
