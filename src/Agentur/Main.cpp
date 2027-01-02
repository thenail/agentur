#include "pch.h"
#include "App.xaml.h"
#include "CommandLine.h"
#include "Host.h"
#include "Link.h"
#include "Probes.h"
#include "Settings.h"
#include "Strings.h"
#include "Trace.h"
#include "Native/Crash.h"
#include "Native/Shell.h"

#include <DispatcherQueue.h>
#pragma comment(lib, "CoreMessaging.lib")

namespace
{
    /// What XAML would generate as the entry point, written out, as in
    /// Kabelpost: the generated one starts XAML with no application here.
    int RunUi()
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        winrt::Microsoft::UI::Xaml::Application::Start([](auto&&)
        {
            winrt::make<winrt::Agentur::implementation::App>();
        });
        return 0;
    }

    void PumpMessages()
    {
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    /// A second launch asks the running host to show the window or Settings, then exits;
    /// --quit asks it to quit.
    void ForwardToRunningHost(wchar_t const* type)
    {
        HWND host = FindWindowExW(HWND_MESSAGE, nullptr, Agentur::Link::HostClass().c_str(), nullptr);
        if (!host) return;

        DWORD hostProcess = 0;
        GetWindowThreadProcessId(host, &hostProcess);
        AllowSetForegroundWindow(hostProcess);

        Agentur::Link::Endpoint sender(L"Agentur.Launcher", nullptr);
        sender.Send(host, Agentur::Link::Make(type));
    }

    /// Windows hands a lower priority down to what a program starts, and Task
    /// Scheduler gives one by default. Started so, by a script or by an agent,
    /// the windows, the chat pages and the agents would all wait behind other
    /// programs, and as long as Agentur runs.
    void LeaveLowPriority()
    {
        auto priority = GetPriorityClass(GetCurrentProcess());
        if (priority == BELOW_NORMAL_PRIORITY_CLASS || priority == IDLE_PRIORITY_CLASS) SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
    }

    /// The tray process: a Win32 message loop and the dispatcher queue
    /// Windows itself provides - not WinUI's, which would load WinUI.
    int RunHost()
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);

        // One host per session. The handle stays open for the process's life.
        CreateMutexW(nullptr, FALSE, (L"Local\\" + Agentur::Link::HostClass()).c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            if (!Agentur::Native::Shell::StartedAtSignIn())
                ForwardToRunningHost(Agentur::CommandLine::Has(L"--settings") ? Agentur::Link::Type::OpenSettings : Agentur::Link::Type::OpenMain);
            return 0;
        }

        DispatcherQueueOptions options{ sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE };
        winrt::Windows::System::DispatcherQueueController controller{ nullptr };
        winrt::check_hresult(CreateDispatcherQueueController(
            options, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(controller))));

        Agentur::Trace::Clear();
        Agentur::Trace::Log(L"startup: " + Agentur::Native::Shell::Version());
        Agentur::Strings::UseDisplayLanguage();

        {
            Agentur::Host host(controller.DispatcherQueue());
            PumpMessages();
        }

        // Anything still queued runs down before the thread goes.
        DWORD thread = GetCurrentThreadId();
        controller.ShutdownQueueAsync().Completed([thread](auto&&, auto&&) { PostThreadMessageW(thread, WM_QUIT, 0, 0); });
        PumpMessages();
        return 0;
    }
}

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    using Agentur::CommandLine::Has;

    // A crash written down, whichever process it is (Native/Crash.h).
    Agentur::Native::Crash::Install(Has(L"--ui") ? L"ui" : L"host");
    LeaveLowPriority();

    if (Has(L"--ui")) return RunUi();
    // Before the host's single-instance check, so it runs beside one.
    if (Has(L"--probe-agents")) return Agentur::Probes::RunAgentsProbe();
    if (Has(L"--probe-link")) return Agentur::Probes::RunLinkProbe();
    if (auto target = Agentur::CommandLine::Value(L"--probe-link")) return Agentur::Probes::RunLinkSender(*target);
    if (Has(L"--probe-appdata")) return Agentur::Probes::RunAppDataProbe();
    if (auto folder = Agentur::CommandLine::Value(L"--probe-panel")) return Agentur::Probes::RunPanelProbe(*folder);
    if (auto folder = Agentur::CommandLine::Value(L"--probe-panel-window")) return Agentur::Probes::RunPanelWindowProbe(*folder);
    if (Has(L"--quit"))
    {
        ForwardToRunningHost(Agentur::Link::Type::Quit);
        return 0;
    }
    return RunHost();
}
