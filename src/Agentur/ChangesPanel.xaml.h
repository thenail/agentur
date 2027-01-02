#pragma once

#include <functional>
#include <map>
#include "ChangesPanel.g.h"
#include "Services.h"

namespace winrt::Agentur::implementation
{
    /// What has changed: not committed, and by commit; without git, what one
    /// conversation has changed. Core's Git/View words it, and the page
    /// (Chat\git.js) shows it. Commit and Sync ask an agent that keeps no
    /// conversation; all else that is to be done with git is said in the chat.
    struct ChangesPanel : ChangesPanelT<ChangesPanel>
    {
        ChangesPanel() = default;
        void InitializeComponent();

        void Use(::Agentur::Services* services);
        void Leave();
        /// The text size from Settings, when it changes.
        void ShowSize();
        /// A folder, and one of its conversations if there is one. project:
        /// its name, when it is not the one of the chat beside.
        void Show(std::wstring const& folder, std::wstring const& conversation, std::wstring const& project);
        std::wstring const& Folder() const { return m_folder; }
        /// Has an agent do it, commit or sync, unless one is at work there.
        /// leave: the files that a commit is not to have.
        void DoChore(std::wstring const& what, ::Agentur::Core::Json::Value const* leave = nullptr);
        void FocusPage() { Page().Focus(Microsoft::UI::Xaml::FocusState::Programmatic); }

        std::function<void()> Close;
        /// A file is opened whole, and wants the room of the chats; or it is
        /// closed again.
        std::function<void(bool)> Cover;
        /// Closes the file that is open whole, if there is one.
        void CloseFile();
        /// Keys pressed in the page that are the window's.
        std::function<void(std::wstring const&)> Key;

        void OnClose(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { if (Close) Close(); }
        void OnRefresh(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);

        /// For the probe.
        Microsoft::UI::Xaml::Controls::WebView2 View() { return Page(); }

    private:
        using File = ::Agentur::Core::Git::File;
        using Value = ::Agentur::Core::Json::Value;

        fire_and_forget StartPage();
        void OnPageMessage(std::wstring const& json);
        void Post(Value const& message);
        /// The heading and the list as they are now.
        void Draw();
        /// Asks for what the list on show is made of, if it is not at hand.
        void Fetch();
        void OnEdits(Value const& message);
        /// The Commit and Sync buttons, and what the agent said below them.
        /// changed: there is something to commit; sync: how far it is behind
        /// or ahead, in words; ahead and behind: the commits Sync would push
        /// and pull, shown on the button.
        Value ChoreView(bool changed, std::wstring const& sync, int ahead, int behind) const;
        /// A Commit or Sync that went well is over once the files change
        /// after it: what it said is about what was there before.
        void ForgetOldChore(::Agentur::Repositories::Repository const& repository);
        /// The files as first read after it was over (Ended), to see when
        /// they change.
        std::optional<std::pair<ULONGLONG, std::vector<File>>> m_choreLeft;
        std::wstring ViewKey() const { return m_folder + L"\n" + m_conversation; }
        Value const* Status() const;
        /// The commit that its working copy began from, if it has one.
        std::wstring Base() const;
        bool InGit() const;
        /// whole: with all of the file around what has changed.
        void OpenFile(std::wstring const& key, std::wstring const& commit, bool whole = false);
        void SetCover(bool on);
        bool m_covers{ false };
        /// The file that was opened whole, when what is in it comes from the host.
        std::wstring m_wholeOf;

        ::Agentur::Services* m_services{};
        std::vector<int> m_heard;
        std::wstring m_folder, m_conversation, m_project;
        /// The files on the list, and in each commit that is opened.
        std::vector<File> m_since;
        bool m_sinceKnown{ false };
        std::vector<::Agentur::Core::Git::Edited> m_edits;
        bool m_editsKnown{ false };
        std::vector<::Agentur::Core::Git::Commit> m_commits;
        bool m_commitsKnown{ false };
        /// What the commits were read at, and what they came of.
        std::wstring m_commitsOf, m_commitsCame;
        std::wstring CommitsKey() const;
        /// The branches, read when the commits are and every round. One
        /// chosen whose commits are shown instead, those it has that the one
        /// checked out has not; empty for the one checked out. It is kept
        /// while the view is open on that folder, and not stored.
        std::vector<::Agentur::Core::Git::Branch> m_branches;
        bool m_branchesKnown{ false };
        std::wstring m_branch;
        void TakeBranches(std::vector<::Agentur::Core::Git::Branch> const& branches);
        std::map<std::wstring, std::vector<File>> m_inCommit;
        /// What the conversation did last, to see when it has done more.
        std::wstring m_did;
        bool m_pageReady{ false };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_soon{ nullptr }, m_rounds{ nullptr };
    };
}

namespace winrt::Agentur::factory_implementation
{
    struct ChangesPanel : ChangesPanelT<ChangesPanel, implementation::ChangesPanel>
    {
    };
}
