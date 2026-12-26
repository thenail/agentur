#include "pch.h"
#include "QuickWindow.xaml.h"
#if __has_include("QuickWindow.g.cpp")
#include "QuickWindow.g.cpp"
#endif
#include <shellscalingapi.h>
#include "CommandLine.h"
#include "Link.h"
#include "Phone.h"
#include "Native/TextScale.h"
#include "Strings.h"
#include "Trace.h"

#pragma comment(lib, "shcore.lib")

using namespace winrt;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using Microsoft::UI::Xaml::Controls::ToolTipService;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Ui = ::Agentur::Core::Ui;

namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr double Width = 720, Tall = 640;
        /// What is round the message box in an empty chat.
        constexpr double RoundTheBox = 172;
        /// Its id among the windows, for Services::Looks.
        constexpr int Me = 1;

        /// For tests: beside the screen, and never in front.
        bool Away()
        {
            static bool const away = ::Agentur::CommandLine::Has(L"--probe-away");
            return away;
        }
    }

    void QuickWindow::InitializeComponent()
    {
        QuickWindowT::InitializeComponent();
        auto presenter = OverlappedPresenter::Create();
        presenter.SetBorderAndTitleBar(true, false);
        presenter.IsResizable(false);
        presenter.IsMaximizable(false);
        presenter.IsMinimizable(false);
        presenter.IsAlwaysOnTop(!Away());
        AppWindow().SetPresenter(presenter);
        AppWindow().IsShownInSwitchers(false);
        ToolTipService::SetToolTip(OpenButton(), box_value(Strings::Get(L"TrayOpen")));
        Automation::AutomationProperties::SetName(OpenButton(), Strings::Get(L"TrayOpen"));
        Root().KeyDown([this](auto&&, Input::KeyRoutedEventArgs const& e)
        {
            if (e.Key() != Windows::System::VirtualKey::Escape) return;
            e.Handled(true);
            HideNow();
        });
        Activated([this](auto&&, WindowActivatedEventArgs const& e)
        {
            m_front = e.WindowActivationState() != WindowActivationState::Deactivated;
            if (m_panel && m_front) m_panel->TakeDraft();
            TellLook();
            if (m_front || !m_shown || Away()) return;
            // Choosing a file is a window of its own, and this one waits for it.
            DispatcherQueue().TryEnqueue([weak = get_weak()]
            {
                auto self = weak.get();
                if (self && !self->m_front && IsWindowEnabled(self->Hwnd())) self->HideNow();
            });
        });
        // Alt+F4.
        AppWindow().Closing([this](auto&&, AppWindowClosingEventArgs const& e)
        {
            e.Cancel(true);
            HideNow();
        });
    }

    HWND QuickWindow::Hwnd() { return Microsoft::UI::GetWindowFromWindowId(AppWindow().Id()); }

    void QuickWindow::Use(::Agentur::Services* services)
    {
        m_services = services;
        m_panel = make_self<ChatPanel>();
        m_panel->Quick = true;
        m_panel->BeginIn = [this](std::wstring) { GoToMain(); };
        m_panel->Limits = [this](long long project) { HideNow(); if (Limits) Limits(project); };
        m_panel->SetUp = [this] { HideNow(); if (SetUp) SetUp(); };
        m_panel->Escape = [this] { HideNow(); };
        m_panel->Grew = [this] { Fit(); };
        m_panel->Reach = [this](bool on)
        {
            m_tall = on && !m_services->Settings.PhoneExplained;
            Fit();
            ::Agentur::Phone::SetAsync(*m_services, Root().XamlRoot(), Root().ActualTheme(), m_panel->Id(), on);
        };
        m_panel->Use(services);
        m_panel->SetCalm(true);
        Place().Children().Append(*m_panel);
        m_panel->Loaded([this](auto&&, auto&&) { if (!Away()) m_panel->FocusComposer(); });
        m_heard = m_services->ConversationChanged.Add([this](std::wstring const& id, bool) { OnConversation(id); });
        m_dresser.Use(*this, Root());
        m_sized = m_services->SettingsChanged.Add([this, size = ::Agentur::Native::TextScale::Chosen]() mutable
        {
            if (std::exchange(size, ::Agentur::Native::TextScale::Chosen) != ::Agentur::Native::TextScale::Chosen) ::Agentur::Native::TextScale::Refresh(Root());
            m_dresser.Follow();
        });
    }

    void QuickWindow::Leave()
    {
        m_shown = false;
        m_services->ConversationChanged.Remove(m_heard);
        m_services->SettingsChanged.Remove(m_sized);
        m_panel->Leave();
    }

    Value const* QuickWindow::Status(std::wstring const& id) const
    {
        for (auto const& conversation : m_services->Conversations)
            if (!id.empty() && TextOf(conversation, L"id") == id) return &conversation;
        return nullptr;
    }

    void QuickWindow::Toggle()
    {
        if (m_shown && (m_front || Away())) return HideNow();
        if (!m_shown)
        {
            m_panel->Start();
            // The same one while it goes on, and otherwise something new.
            auto status = Status(m_panel->Id());
            auto state = status ? Ui::MainModel::StateOf(*status) : Ui::Showing::Idle;
            bool goes = status && !TextOf(*status, L"title").empty() &&
                        (state == Ui::Showing::Waiting || state == Ui::Showing::Working || state == Ui::Showing::Queued || TextOf(*status, L"state") == L"starting");
            if (goes) m_panel->ShowAgain();
            else ShowEmpty();

            POINT pointer{};
            GetCursorPos(&pointer);
            auto monitor = MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST);
            MONITORINFO info{ sizeof(info) };
            GetMonitorInfoW(monitor, &info);
            UINT dpi = 96, same = 96;
            GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &same);
            m_work = info.rcWork;
            m_scale = dpi / 96.0;
        }
        m_shown = true;
        m_tall = false;
        Fit();
        AppWindow().Show(!Away());
        // Once more: moving to a screen with another scale resizes it.
        Fit();
        if (!Away())
        {
            Activate();
            SetForegroundWindow(Hwnd());
        }
        // Also what makes it the window in front.
        if (!Away()) m_panel->FocusComposer();
        TellLook();
        ::Agentur::Trace::Log(L"quick: shown");
    }

    void QuickWindow::HideNow()
    {
        if (!std::exchange(m_shown, false)) return;
        m_panel->KeepDraft();
        AppWindow().Hide();
        m_front = false;
        TellLook();
        if (Hidden) Hidden();
    }

    void QuickWindow::GoToMain()
    {
        auto id = m_panel->Empty() ? std::wstring() : m_panel->Id();
        HideNow();
        if (OpenMain) OpenMain(id);
    }

    void QuickWindow::ShowEmpty()
    {
        std::wstring id;
        for (auto const& each : m_services->Conversations)
            if (TextOf(each, L"title").empty()) id = TextOf(each, L"id");
        m_panel->Show(id);
        if (!id.empty()) return;
        // In the last folder: the host knows.
        auto message = Link::Make(Link::Type::NewConversation);
        message.Set(L"quietly", true);
        m_services->Send(message);
    }

    void QuickWindow::OnConversation(std::wstring const& id)
    {
        auto status = Status(id);
        if (!status) return;
        bool blank = TextOf(*status, L"title").empty();
        if (blank && m_shown && m_panel->Empty() && m_panel->Id() != id) m_panel->Show(id);
        if (m_panel->Id() != id) return;
        // Deleted.
        if (::Agentur::Core::Json::IsSet(*status, L"lost")) m_panel->Show({}, {}, false);
        Fit();
        TellLook();
    }

    void QuickWindow::Fit()
    {
        if (!m_panel || !m_shown) return;
        bool empty = m_panel->Empty();
        TitleText().Text(empty ? std::wstring() : m_panel->Title());
        auto high = m_work.bottom - m_work.top, wide = m_work.right - m_work.left;
        auto tall = (std::min)(static_cast<long>(Tall * m_scale), high * 9 / 10);
        auto height = empty && !m_tall ? (std::min)(static_cast<long>((RoundTheBox + m_panel->BoxHeight()) * m_scale), tall) : tall;
        auto width = (std::min)(static_cast<long>(Width * m_scale), wide * 9 / 10);
        // It grows downwards, and all of it has room then.
        auto left = Away() ? -6000 : m_work.left + (wide - width) / 2, top = Away() ? 100 : m_work.top + (high - tall) / 2;
        auto now = AppWindow().Size();
        auto at = AppWindow().Position();
        if (now.Width == width && now.Height == height && at.X == left && at.Y == top) return;
        AppWindow().MoveAndResize({ left, top, width, height });
    }

    void QuickWindow::TellLook()
    {
        if (!m_services || !m_services->Looks) return;
        std::vector<std::wstring> ids;
        if (m_shown && !m_panel->Id().empty()) ids.push_back(m_panel->Id());
        m_services->Looks(Me, ids, m_front && m_shown);
    }
}
