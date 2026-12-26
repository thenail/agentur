#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Reads the tasks of a project, which are Markdown files in the format of
/// Backlog.md (DESIGN.md section 8, the Tasks page). It never writes them.
namespace Agentur::Core::Tasks
{
    struct Criterion
    {
        std::wstring Text;
        bool Met{ false };
        bool operator==(Criterion const&) const = default;
    };

    struct Task
    {
        /// Its whole path.
        std::wstring File;
        /// False when the file could not be made sense of: then there is
        /// nothing but its name.
        bool Understood{ false };
        /// "FAM-5".
        std::wstring Id;
        std::wstring Title, Status, Priority;
        std::vector<std::wstring> DependsOn;
        /// The feature it is a part of: the number or the title of a milestone.
        std::wstring Milestone;
        /// Where it was put by hand; those without come last.
        std::optional<double> Ordinal;
        /// Markdown.
        std::wstring Description;
        std::vector<Criterion> Criteria;
        /// It is in the folder for those that are done.
        bool Completed{ false };
        /// When it got its status; 0 when it is not told.
        double Since{ 0 };
        bool operator==(Task const&) const = default;
    };

    struct Settings
    {
        /// In the project, "backlog" when it is not said.
        std::wstring Folder;
        std::vector<std::wstring> Statuses{ L"To Do", L"In Progress", L"Done" };
    };

    Task ReadTask(std::string_view utf8, std::wstring const& file);
    Settings ReadSettings(std::string_view utf8);

    struct Board
    {
        std::vector<std::wstring> Statuses;
        std::vector<Task> Tasks;
        /// They are written as tasks are; only number and title are used.
        std::vector<Task> Milestones;

        bool IsDone(Task const& task) const;
        /// Begun and not done.
        bool IsAtWork(Task const& task) const;
        /// Those it depends on that are not done. One that is not here any
        /// more is not waited for.
        std::vector<Task const*> WaitsFor(Task const& task) const;
        Task const* Find(std::wstring_view id) const;
        bool operator==(Board const&) const = default;
    };

    /// Remembers the files, so that only those that are different are read
    /// again. For one thread at a time.
    class Reader
    {
    public:
        /// Nothing when the project has no tasks in this format.
        std::optional<Board> Read(std::wstring const& project);

        /// How many files have been read, for the tests.
        int Opened() const { return m_opened; }

    private:
        struct Known
        {
            long long Time{ 0 }, Size{ 0 };
            Task Is;
        };
        std::map<std::wstring, std::map<std::wstring, Known>> m_known;
        int m_opened{ 0 };
    };
}
