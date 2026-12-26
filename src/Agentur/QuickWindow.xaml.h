#pragma once

#include "QuickWindow.g.h"
#include "ChatPanel.xaml.h"
#include "Look.h"
#include "Services.h"

namespace winrt::Agentur::implementation
{
    struct QuickWindow : QuickWindowT<QuickWindow>
    {
        QuickWindow() = default;
        void InitializeComponent();

        void Use(::Agentur::Services* services);
        /// The shortcut: shows it, or hides it when it is in front.
        void Toggle();
        void Leave();
        bool IsShown() const { return m_shown; }
        com_ptr<implementation::ChatPanel> Panel() const { return m_panel; }

        /// It was hidden, whatever by.
        std::function<void()> Hidden;
        /// Shows a conversation in the main window; "" is the empty chat.
        std::function<void(std::wstring const& id)> OpenMain;
        std::function<void(long long project)> Limits;
        std::function<void()> SetUp;

        void OnOpen(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { GoToMain(); }

    private:
        void HideNow();
        void GoToMain();
        /// Shows the conversation nothing has been said in yet, or asks the
        /// host for one.
        void ShowEmpty();
        void OnConversation(std::wstring const& id);
        /// How large, for what is in it. Its top stays where it is.
        void Fit();
        void TellLook();
        ::Agentur::Core::Json::Value const* Status(std::wstring const& id) const;
        HWND Hwnd();

        ::Agentur::Services* m_services{};
        com_ptr<implementation::ChatPanel> m_panel;
        ::Agentur::Look::Dresser m_dresser;
        int m_heard{ 0 }, m_sized{ 0 };
        bool m_shown{ false }, m_front{ false };
        /// A question is on the screen, which needs room.
        bool m_tall{ false };
        /// The screen it is on, and how many of its pixels make one here.
        RECT m_work{};
        double m_scale{ 1 };
    };
}

namespace winrt::Agentur::factory_implementation
{
    struct QuickWindow : QuickWindowT<QuickWindow, implementation::QuickWindow>
    {
    };
}
