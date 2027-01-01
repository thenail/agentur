#pragma once

#include <string>
#include "Chat/Words.h"
#include "Tasks/Backlog.h"
#include "Todo/TodoList.h"

/// What the Tasks page is given to draw, as the page Chat\list.js has it
/// (Tasks/View.h).
namespace Agentur::Core::Todo
{
    /// Groups: what is late, today's, that of the next two weeks, then each
    /// project with the rest, and last what was done in the last week. An item is
    /// in one of them. today is as Today() says it.
    ///
    /// The list has the items of every project, so a number is not enough. A
    /// line's key is "todo 12|C:\Dev\Park", and its buttons' "start 12|...",
    /// "done 12|...", "delete 12|..." and "undo 12|...". That for all of several
    /// steps is "start group 12|...", with the first of them, and for all
    /// that is left of a feature "start feature 12|...". unread are the
    /// projects whose list could not be read, and bare those that have none:
    /// they are last, each a line "fill 0|..." that is pressed as a button.
    Json::Value Page(List const& list, std::wstring const& today, double now, Chat::Say const& say, std::wstring const& language, std::vector<std::wstring> const& unread = {}, std::vector<std::wstring> const& bare = {});

    /// The Tasks tab of a project's page: the items of its list, and the tasks
    /// it keeps in files of its own, if it does, as one list. What is due
    /// comes first. All that is done is in `done`, { key, title, end, groups },
    /// a line that opens, with a group for each day. A task's key is its file,
    /// which never has the | that is in an item's.
    Json::Value ProjectPage(List const& list, Tasks::Board const* board, std::wstring const& today, double now, Chat::Say const& say, std::wstring const& language, std::vector<std::wstring> const& unread = {});

    /// Which one a key is of.
    struct Of
    {
        int Number{ 0 };
        std::wstring Project;
    };
    Of WhichOf(std::wstring const& key);

    /// Under a line when it is opened.
    Json::Value Details(Item const& item);

    /// How many are late or for today.
    int Pressing(List const& list, std::wstring const& today);

    /// For the message box: to begin with one, or with all the steps that the
    /// one is a part of.
    std::wstring MessageFor(Item const& item, Chat::Say const& say);
    std::wstring MessageForGroup(List const& list, Item const& one, Chat::Say const& say);
    std::wstring MessageForFeature(List const& list, Item const& one, Chat::Say const& say);

    /// Whether two features are the same one: agents write them in their own way.
    bool SameFeature(std::wstring const& a, std::wstring const& b);
}
