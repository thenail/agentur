#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "Event.h"
#include "Git/Git.h"
#include "Json.h"
#include "Library.h"

namespace Agentur
{
    /// What has changed in the projects' folders, as git sees it (DESIGN.md
    /// section 11). In the window's process, so that nothing is read while
    /// there is none. It only reads: no command here writes anything.
    ///
    /// Git runs on two threads of this object's, one for what is kept up to
    /// date and one for what the user has asked to see, and never twice at
    /// the same time for the same. Everything else, and all that is called,
    /// is on the main thread.
    class Repositories
    {
    public:
        struct Repository
        {
            /// Read at least once. Not Git: the folder is not in one.
            bool Known{ false }, Git{ false };
            /// The top of it, and from there to the folder: "src/app/".
            std::wstring Top, Within;
            Core::Git::Status Now;
            /// The lines are of what Now has.
            bool Counted{ false };
            bool Reading{ false };
            /// It takes long, so it is not read at every step.
            bool Slow() const { return Took > 5'000; }
            ULONGLONG ReadAt{ 0 }, Took{ 0 };
        };
        enum class Why
        {
            /// It came on show; again if that was long ago.
            Shown,
            /// Something may have changed: an agent did something, or time
            /// has passed.
            Step,
            /// An agent is done.
            Now,
            /// The user waits for it, so the pause between reads is skipped.
            Asked,
        };

        explicit Repositories(winrt::Microsoft::UI::Dispatching::DispatcherQueue const& dispatcher);
        ~Repositories();

        Repository const* Of(std::wstring const& folder) const;
        /// The caller has made sure that the user trusts the folder.
        void Look(std::wstring const& folder, Why why);
        /// Whose lines are counted as well; empty for none.
        void SetDetailed(std::wstring const& folder);

        /// The folder, when something of it is different.
        Event<std::wstring const&> Changed;
        /// Commits that came on the branch since the last time, the oldest
        /// first.
        Event<std::wstring const&, std::vector<Core::Git::Commit> const&> Committed;

        // For the page. The answers come on the main thread, unless this is
        // gone by then.
        using Blocks = std::function<void(Core::Json::Value const&)>;
        /// One file of what is not committed.
        void Diff(std::wstring const& folder, Core::Git::File const& file, Blocks then, bool whole = false) { DiffSince(folder, {}, file, std::move(then), whole); }
        /// The same since a commit.
        void DiffSince(std::wstring const& folder, std::wstring const& base, Core::Git::File const& file, Blocks then, bool whole = false);
        void DiffIn(std::wstring const& folder, std::wstring const& commit, Core::Git::File const& file, Blocks then, bool whole = false);
        /// A file on disk as it is now, all of it, for the viewer over a page:
        /// what is not committed of it marked, when it is in the folder's
        /// repository. A picture as one; of a long text its beginning; for
        /// what is neither, a note that says so.
        void Whole(std::wstring const& folder, std::wstring const& path, Blocks then);
        using Files = std::function<void(std::vector<Core::Git::File> const&)>;
        /// What a working copy has that the commit it began from had not.
        void Since(std::wstring const& folder, std::wstring const& base, Files then);
        void FilesIn(std::wstring const& folder, std::wstring const& commit, Files then);
        /// The latest on the branch that is checked out; or, given another
        /// branch here, those it has that the one checked out has not.
        void Commits(std::wstring const& folder, std::function<void(std::vector<Core::Git::Commit> const&)> then, std::wstring const& branch = {});
        /// The branches here and on servers, the latest first. Also of a
        /// folder that is not read otherwise; the caller has made sure that
        /// the user trusts it.
        void Branches(std::wstring const& folder, std::function<void(std::vector<Core::Git::Branch> const&)> then);

        static constexpr int MostFiles = 1000;
        static constexpr int MostCommits = 50;
        static constexpr int MostBranches = 200;

    private:
        struct Entry : Repository
        {
            std::wstring Folder;
            bool Wanted{ false }, AtOnce{ false };
        };
        static std::wstring KeyOf(std::wstring folder);
        void Rounds();
        void Read(Entry& entry);
        void Post(std::function<void()> work);
        template <class Result>
        void Ask(std::function<Result()> work, std::function<void(Result const&)> then);

        winrt::Microsoft::UI::Dispatching::DispatcherQueue m_dispatcher{ nullptr };
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer m_rounds{ nullptr };
        std::map<std::wstring, Entry> m_all;
        std::wstring m_detailed;
        /// Gone with this object: what is still queued for it checks first.
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
        std::unique_ptr<Worker> m_reader, m_asked;
    };
}
