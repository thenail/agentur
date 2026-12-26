#pragma once

#include <functional>
#include <string>
#include <winrt/Microsoft.UI.Xaml.h>

namespace Agentur
{
    struct Services;
}

/// Remote Control in the window (DESIGN.md section 6): the agent's own app
/// can follow a conversation and steer it.
namespace Agentur::Phone
{
    /// What starts it in the message box.
    bool IsCommand(std::wstring const& text);

    /// Turns it on or off. The first time it is turned on, it says what that
    /// means and asks.
    winrt::fire_and_forget SetAsync(Services& services, winrt::Microsoft::UI::Xaml::XamlRoot root, winrt::Microsoft::UI::Xaml::ElementTheme theme,
                                    std::wstring id, bool on);
}
