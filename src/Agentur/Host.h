#pragma once

#include "Conversations.h"
#include "Link.h"
#include "Settings.h"
#include "Panel/PanelWindow.h"
#include "Shortcut.h"
#include "TrayIcon.h"

namespace Agentur
{
    /// The process in the tray (DESIGN.md section 3): the icon, the settings
    /// file's only writer, the one that starts the window, and the agents' owner:
    /// closing the window leaves them at work. The only one that opens the store.
    class Host
    {
    public:
        explicit Host(winrt::Windows::System::DispatcherQueue const& dispatcher);
        ~Host();

        Host(Host const&) = delete;
        Host& operator=(Host const&) = delete;

    private:
        enum class UiState { None, Starting, Connected };

        void OnTrayRightClick();
        /// What the window is to do, as its command line has it: --main,
        /// --settings, --quick, --open=<conversation>, --use=<project>.
        void Open(std::wstring const& action);
        void LaunchUi(std::wstring const& action);
        /// The same as a message, for one that runs.
        static Link::Message MessageFor(std::wstring const& action);
        void OnMessage(Link::Message const& message);
        void OnUiConnected(HWND hwnd);
        void OnUiGone();
        /// Saves them and tells the window.
        void KeepSettings();
        void MakeConversations();
        void DeleteStored();
        /// A conversation in the folder, or in the last one used when it is
        /// empty.
        void NewConversation(std::wstring folder, std::wstring const& agent, bool show, bool keep = false, std::wstring const& terminal = {});
        void Send(Link::Message const& message);
        /// Asks first when agents would be cut off.
        void AskToQuit();
        void Quit();

        // The taskbar (DESIGN.md section 9)
        void TogglePanel();
        /// The badge, the panel and the notifications, as it is now; Soon:
        /// once for all that changes at the same time.
        void LookSoon();
        void Look();
        void FillPanel(std::vector<Core::Ui::Entry> const& entries);
        void ShowNotice(Core::Ui::Notice const& notice);
        void WarnOfMemory(long long project, std::wstring const& name);
        /// Of the settings: the quick window's shortcut, and staying awake.
        void Apply();
        void StayAwake();
        /// Has a window process wait for the shortcut, in a while: starting
        /// one takes longer than the user should have to wait then.
        void WaitForShortcut(std::chrono::seconds in);
        winrt::Windows::System::DispatcherQueueTimer m_waitSoon{ nullptr };

        winrt::Windows::System::DispatcherQueue m_dispatcher{ nullptr };
        Core::AppSettings m_settings;
        /// The one the panel has.
        std::wstring m_theme;
        std::unique_ptr<Link::Endpoint> m_link;
        std::unique_ptr<TrayIcon> m_tray;
        std::unique_ptr<Panel::Window> m_panel;
        Core::Ui::Notices m_notices;
        std::optional<Core::Shortcut> m_shortcut;
        bool m_shortcutTaken{ false };
        bool m_looking{ false }, m_asking{ false }, m_awake{ false };
        std::unique_ptr<Conversations> m_conversations;

        UiState m_uiState{ UiState::None };
        HWND m_uiHwnd{};
        HANDLE m_uiProcess{};
        HANDLE m_uiWait{};
        DWORD m_uiProcessId{ 0 };
        std::wstring m_pendingAction;
        /// Gone with this object: what is still queued for it checks first.
        std::shared_ptr<bool> m_alive{ std::make_shared<bool>(true) };
    };
}
