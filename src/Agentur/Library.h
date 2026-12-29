#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "Agents/Agent.h"
#include "Agents/Claude/Transcript.h"

namespace Agentur
{
    /// Finds the conversations that other programs have had with Claude Code
    /// (DESIGN.md section 5), and reads their text for the search. On a
    /// thread of its own; the events come there. It only reads Claude Code's
    /// files, and of those that tell what is running only the .json ones: the
    /// files beside them hold keys. Of other agents it only sees which
    /// conversations are open somewhere (Agents::Agent::Open).
    class Library
    {
    public:
        struct File
        {
            std::wstring Path;
            long long Size{ 0 };
            long long Time{ 0 };
            /// Nothing when nobody has said anything in it.
            std::optional<Core::Agents::Claude::Transcript::Summary> About;
        };
        struct Seen
        {
            /// New, or changed since last.
            std::vector<File> Changed;
            std::set<std::wstring> All;
            /// Folders that are not there any more.
            std::set<std::wstring> Gone;
            bool Checked{ false };
        };
        struct ToIndex
        {
            std::wstring Conversation, File;
            long long To{ 0 };
        };
        struct Events
        {
            std::function<void(Seen)> Looked;
            /// The conversations open in any process now, with its number.
            std::function<void(std::map<std::wstring, unsigned long>)> Running;
            /// All that a conversation has read and written, after more of it was counted.
            std::function<void(std::wstring conversation, double input, double output)> Counted;
        };

        /// files and folders: what is known from before.
        Library(std::vector<File> files, std::set<std::wstring> folders, Events events);
        ~Library();

        /// The user has come to look: now, and not at the next change.
        void Look();
        /// To be told of when they are gone, too.
        void Watch(std::set<std::wstring> folders);
        /// To be read for the search, in this order, instead of what is left
        /// from last time.
        void Index(std::vector<ToIndex> files);

        /// To have the tokens in it and in its sub-agents' files counted
        /// (Usage/Tokens). What has been counted is not read again.
        void Count(std::wstring const& conversation, std::wstring const& file);
        /// The same for an agent without files, which is asked with program:
        /// key stands for the conversation's file, and once it is counted to
        /// at least to, it is not asked again (Agents::Agent::RepliesIn).
        void Count(std::wstring const& conversation, std::wstring const& key, long long to, std::wstring const& program, std::vector<std::wstring> const& arguments,
                   std::vector<Core::Usage::Reply> (*replies)(std::string_view));
        bool Counting() const { return m_counting; }

        /// Where Claude Code keeps its files.
        static std::wstring Folder();

    private:
        void Run();
        void Scan(bool folders);
        void SeeRunning();
        std::vector<Core::Agents::Mark> const& MarksOf(Core::Agents::Agent const& agent);
        /// Whether there was anything new in it to read.
        bool IndexNext();
        void CountNext();

        Events m_events;
        std::map<std::wstring, std::pair<long long, long long>> m_known;
        std::set<std::wstring> m_folders;
        std::map<std::wstring, unsigned long> m_running;
        bool m_toldRunning{ false };
        std::map<std::wstring, std::pair<ULONGLONG, std::vector<Core::Agents::Mark>>> m_marks;

        std::mutex m_lock;
        std::set<std::wstring> m_moreFolders;
        std::vector<ToIndex> m_toIndex; // the next one last
        struct ToCount
        {
            std::wstring Conversation, File;
            /// For one that is asked.
            long long To{ 0 };
            std::wstring Program;
            std::vector<std::wstring> Arguments;
            std::vector<Core::Usage::Reply> (*Replies)(std::string_view){ nullptr };
        };
        std::deque<ToCount> m_toCount;
        /// Asks next for one that is asked for.
        bool CountAsked(ToCount const& next);
        std::atomic<bool> m_look{ true }, m_stopping{ false }, m_counting{ false };
        HANDLE m_wake{};
        std::thread m_thread;
    };

    /// Does one thing after another on a thread of its own.
    class Worker
    {
    public:
        /// priority: what the user waits for goes before what other programs
        /// do in the background.
        explicit Worker(int priority = THREAD_PRIORITY_NORMAL);
        ~Worker();
        void Post(std::function<void()> work);

    private:
        std::mutex m_lock;
        std::condition_variable m_wake;
        std::deque<std::function<void()>> m_work;
        bool m_stopping{ false };
        std::thread m_thread;
    };
}
