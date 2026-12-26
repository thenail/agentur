#pragma once

#include <functional>
#include <map>
#include "ChangesPanel.g.h"
#include "Services.h"

namespace winrt::Agentur::implementation
{
    /// What has changed: not committed, by one conversation, and by commit.
    /// Core's Git/View words it, and the page (Chat\git.js) shows it. It
    /// only shows: what is to be done with git is said in the chat.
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
        void Choose(std::wstring const& tab);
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
        std::wstring ViewKey() const { return m_tab + L"\n" + m_folder + L"\n" + m_conversation; }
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
        std::wstring m_tab{ L"now" };
        /// The files on the list, and in each commit that is opened.
        std::vector<File> m_since;
        bool m_sinceKnown{ false };
        std::vector<::Agentur::Core::Git::Edited> m_edits;
        bool m_editsKnown{ false };
        std::vector<::Agentur::Core::Git::Commit> m_commits;
        bool m_commitsKnown{ false };
        /// What the commits were read at.
        std::pair<std::wstring, int> m_commitsOf;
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
