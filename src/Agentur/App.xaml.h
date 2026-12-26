#pragma once

#include "App.xaml.g.h"
#include "Link.h"
#include "MainWindow.xaml.h"
#include "QuickWindow.xaml.h"
#include "ChatProbe.h"
#include "Services.h"

namespace winrt::Agentur::implementation
{
    /// The UI process: started by the host (see Link.h), and gone when its
    /// window is closed.
    struct App : AppT<App>
    {
        App();

        void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);

    private:
        void OnMessage(::Agentur::Link::Message const& message);
        void OpenMain(bool settings);
        void OpenQuick();
        /// The quick window, not shown yet.
        void MakeQuick();
        /// What the host, or this process's command line, asks to be shown.
        void Do(::Agentur::Link::Message const& message);
        void Looks(int window, std::vector<std::wstring> const& ids, bool front);
        /// Ends the process when it has no window any more; in a while, when
        /// the shortcut may be pressed again soon.
        void EndUnseen();
        void Close();

        ::Agentur::Services m_services;
        Windows::UI::ViewManagement::UISettings m_colours;
        std::unique_ptr<::Agentur::Link::Endpoint> m_link;
        HWND m_host{};
        /// To be shown when the conversations are here.
        std::optional<::Agentur::Link::Message> m_later;
        bool m_listed{ false };
        /// The host's state has arrived: a window built before would be empty.
        bool m_ready{ false };
        bool m_exiting{ false };
        com_ptr<MainWindow> m_main;
        com_ptr<QuickWindow> m_quick;
        struct Look { std::vector<std::wstring> Ids; bool Front{ false }; };
        std::map<int, Look> m_looks;
        std::optional<std::vector<std::wstring>> m_seen;
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_linger{ nullptr };
        std::unique_ptr<::Agentur::ChatProbe> m_probe;

        /// Gives up if the host never answers, rather than lingering unseen.
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_helloTimeout{ nullptr };
    };
}
