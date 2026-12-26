#pragma once

#include <functional>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Windows.Foundation.h>

/// The web views the window has: the chats, and the changes beside them. One
/// browser for all of them, each shut in on its own page.
namespace Agentur::WebPage
{
    /// The pages' address. Not a place on the internet: .example never is,
    /// and the web view answers it from the app's own folder.
    inline constexpr wchar_t Origin[] = L"https://agentur.example/";

    /// Gets it ready to navigate; false when WebView2 is not to be had, or
    /// the view was closed meanwhile (left says so).
    winrt::Windows::Foundation::IAsyncOperation<bool> StartAsync(winrt::Microsoft::UI::Xaml::Controls::WebView2 view, std::function<bool()> left);

    /// The window's own material shows through, in light or dark.
    void Paint(winrt::Microsoft::UI::Xaml::Controls::WebView2 const& view, bool dark);
}
