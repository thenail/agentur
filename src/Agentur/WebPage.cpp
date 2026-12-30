#include "pch.h"
#include "WebPage.h"
#include <fstream>
#include <winrt/Microsoft.Web.WebView2.Core.h>
#include "Settings.h"
#include "Trace.h"
#include "Native/Shell.h"

using namespace winrt;
using namespace winrt::Microsoft::Web::WebView2::Core;

namespace Agentur::WebPage
{
    namespace
    {
        uint64_t StartOf(HANDLE process)
        {
            FILETIME start{}, other{};
            GetProcessTimes(process, &start, &other, &other, &other);
            return static_cast<uint64_t>(start.dwHighDateTime) << 32 | start.dwLowDateTime;
        }

        /// Holds the id of the browser process of the page last shown, and
        /// when it started: the id alone may be another program's by now.
        std::wstring BrowserNote() { return Core::AppSettings::DefaultDirectory() + L"\\WebView2\\browser.txt"; }

        void NoteBrowser(uint32_t process)
        {
            winrt::handle browser{ OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process) };
            if (browser) std::ofstream(BrowserNote()) << process << ' ' << StartOf(browser.get());
        }

        /// The browser noted last, when it is still there.
        winrt::handle LastBrowser()
        {
            uint32_t process = 0;
            uint64_t start = 0;
            std::ifstream(BrowserNote()) >> process >> start;
            winrt::handle browser{ process ? OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process) : nullptr };
            if (!browser || !start || StartOf(browser.get()) != start) return {};
            return browser;
        }

        /// One browser for all chats in the window. Made by the first; the
        /// others wait for it.
        Microsoft::Web::WebView2::Core::CoreWebView2Environment s_environment{ nullptr };
        winrt::handle s_made;

        /// The control has a colour of its own behind the page, the window's,
        /// besides DefaultBackgroundColor. It would hide what the window has
        /// there: Mica, or a theme's picture. Should a later WinUI not have
        /// it, the page has a plain background and no more.
        void Clear(Microsoft::UI::Xaml::Controls::WebView2 const& view)
        {
            using Microsoft::UI::Xaml::ElementTheme;
            auto brush = view.Resources().TryLookup(box_value(L"BrushForThemeBackgroundColor")).try_as<Microsoft::UI::Xaml::Media::SolidColorBrush>();
            if (!brush || !brush.Color().A) return;
            brush.Color(Windows::UI::Color{ 0, 0, 0, 0 });
            // It only looks at the brush when it has another theme.
            auto was = view.RequestedTheme();
            view.RequestedTheme(view.ActualTheme() == ElementTheme::Dark ? ElementTheme::Light : ElementTheme::Dark);
            view.RequestedTheme(was);
        }
    }

    Windows::Foundation::IAsyncOperation<bool> StartAsync(Microsoft::UI::Xaml::Controls::WebView2 view, std::function<bool()> left)
    {
        // The brush is made when the page is first seen, after this is told.
        view.Loaded([](Windows::Foundation::IInspectable const& sender, auto&&)
        {
            auto page = sender.as<Microsoft::UI::Xaml::Controls::WebView2>();
            page.DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak = make_weak(page)] { if (auto it = weak.get()) Clear(it); });
        });
        apartment_context ui;
        bool first = !s_made;
        if (first) s_made.attach(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        else
        {
            co_await resume_on_signal(s_made.get());
            co_await ui;
        }
        // The browser of an Agentur that was just closed can live on for ten
        // seconds. Started while it is ending, the new one may never come.
        if (auto last = first ? LastBrowser() : winrt::handle())
        {
            if (!co_await resume_on_signal(last.get(), std::chrono::seconds(1)))
            {
                // It has no window any more, and nothing to save.
                TerminateProcess(last.get(), 0);
                co_await resume_on_signal(last.get(), std::chrono::seconds(3));
                Trace::Log(L"page: ended the last browser");
            }
            co_await ui;
        }
        try
        {
            if (first)
            {
                CoreWebView2EnvironmentOptions options;
                options.ScrollBarStyle(CoreWebView2ScrollbarStyle::FluentOverlay);
                s_environment = co_await CoreWebView2Environment::CreateWithOptionsAsync(L"", L"", options);
                SetEvent(s_made.get());
            }
            // Closed again meanwhile.
            if (left()) co_return false;
            co_await view.EnsureCoreWebView2Async(s_environment);
        }
        catch (hresult_error const& e)
        {
            SetEvent(s_made.get());
            Trace::Log(L"page: WebView2 unavailable: " + std::wstring(e.message()));
            co_return false;
        }

        // Closed while it was being made: there is none, and nothing was thrown.
        auto core = view.CoreWebView2();
        if (!core) co_return false;
        NoteBrowser(core.BrowserProcessId());
        auto settings = core.Settings();
        settings.AreHostObjectsAllowed(false);
        settings.IsStatusBarEnabled(true); // shows where a link really goes
        settings.IsGeneralAutofillEnabled(false);
        settings.IsPasswordAutosaveEnabled(false);
#ifndef _DEBUG
        settings.AreDevToolsEnabled(false);
        // No reloading or printing: this is not a browser.
        settings.AreBrowserAcceleratorKeysEnabled(false);
#endif
        // A PDF in the viewer (DESIGN.md section 8) is the user's own file:
        // nothing to save, and no printing here either.
        try
        {
            settings.HiddenPdfToolbarItems(CoreWebView2PdfToolbarItems::Save | CoreWebView2PdfToolbarItems::SaveAs
                | CoreWebView2PdfToolbarItems::Print | CoreWebView2PdfToolbarItems::FullScreen);
        }
        catch (hresult_error const&) {}

        auto folder = Native::Shell::ExecutablePath();
        folder = folder.substr(0, folder.find_last_of(L'\\')) + L"\\Chat";
        core.SetVirtualHostNameToFolderMapping(L"agentur.example", folder, CoreWebView2HostResourceAccessKind::DenyCors);

        // It stays on its own page: every link goes through the messages it sends.
        core.NavigationStarting([](CoreWebView2 const&, CoreWebView2NavigationStartingEventArgs const& args)
        {
            if (!std::wstring_view(args.Uri()).starts_with(Origin)) args.Cancel(true);
        });
        core.NewWindowRequested([](CoreWebView2 const&, CoreWebView2NewWindowRequestedEventArgs const& args) { args.Handled(true); });
        core.PermissionRequested([](CoreWebView2 const&, CoreWebView2PermissionRequestedEventArgs const& args)
        {
            // Only Agentur's own page may read the clipboard: a terminal pastes with a right click.
            bool paste = args.PermissionKind() == CoreWebView2PermissionKind::ClipboardRead && std::wstring_view(args.Uri()).starts_with(Origin);
            args.State(paste ? CoreWebView2PermissionState::Allow : CoreWebView2PermissionState::Deny);
        });
        co_return true;
    }

    void Paint(Microsoft::UI::Xaml::Controls::WebView2 const& view, bool dark)
    {
        view.DefaultBackgroundColor(Windows::UI::Color{ 0, 0, 0, 0 });
        Clear(view);
        if (auto core = view.CoreWebView2())
            core.Profile().PreferredColorScheme(dark ? CoreWebView2PreferredColorScheme::Dark : CoreWebView2PreferredColorScheme::Light);
    }
}
