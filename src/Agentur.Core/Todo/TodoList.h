#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Json.h"

/// What is to be done in the user's projects, kept by the agents (DESIGN.md
/// section 8, "The to-do list"). Each project has a file of its own in its folder, which
/// several processes read and write: the window, and a helper for each agent
/// at work.
namespace Agentur::Core::Todo
{
    struct Item
    {
        /// By which the agents know it, in its project. Never used again.
        int Number{ 0 };
        /// The project's folder. Not in the file: it is where the file is.
        std::wstring Project;
        std::wstring Title;
        /// Markdown: what whoever does it has to know.
        std::wstring Text;
        /// The day it is to be done, "2027-01-07", or empty.
        std::wstring Due;
        /// Several steps to the same end have this in common.
        std::wstring Group;
        /// Only the user can do it: it takes their hands, devices or accounts.
        bool ForUser{ false };
        /// When, in milliseconds since 1970; Done is 0 until it is.
        double Added{ 0 }, Done{ 0 };
        /// The part of the project it is about, "Terminals": a few broad ones,
        /// by which the user sees what is left. Empty until an agent gives it.
        std::wstring Feature;
        bool operator==(Item const&) const = default;
    };

    struct List
    {
        int Last{ 0 };
        std::vector<Item> Items;

        Item* Find(int number);
        Item const* Find(int number) const { return const_cast<List*>(this)->Find(number); }
        Item& Add(Item item);
        bool operator==(List const&) const = default;

        Json::Value ToJson() const;
        /// Nothing for something else than a list.
        static std::optional<List> FromJson(Json::Value const& value);
    };

    /// "2027-01-07" of a day that there is.
    bool IsDay(std::wstring_view text);
    /// The user's own, as Due has it.
    std::wstring Today();
    /// From one day to another; below 0 when the other is before.
    int DaysTo(std::wstring_view from, std::wstring_view to);

    /// Whether two folders are the same one, however they are written.
    bool SameFolder(std::wstring_view a, std::wstring_view b);

    class File
    {
    public:
        /// .agentur\todo.json in the project's folder.
        explicit File(std::wstring_view project);

        /// Whether the project has a list, also an empty one.
        bool Exists() const;

        /// Empty when there is no file yet; nothing when it cannot be read.
        std::optional<List> Read() const;

        /// Reads, changes and writes it while no other process does. False
        /// when that was not possible, and then all is as it was: a file that
        /// cannot be read is never written over. Those done long ago go. A
        /// folder that is gone is not made again. Git is told to leave the file
        /// out, since the project may be public.
        bool Change(std::function<void(List&)> const& change) const;

    private:
        std::wstring m_project, m_path;
    };
}
