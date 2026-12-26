#pragma once

#include <string_view>
#include <winrt/Microsoft.UI.Xaml.Controls.h>

/// The coloured icons (third_party\fluent-icons), named after what they stand
/// for. The chat page has the same ones.
namespace Agentur::Icons
{
    winrt::Microsoft::UI::Xaml::Controls::ImageIcon Get(std::wstring_view name);

    /// Comes and goes slowly, unless Windows' animations are off.
    void Breathe(winrt::Microsoft::UI::Xaml::UIElement const& element);
    /// Turns slowly round, unless Windows' animations are off.
    void Turn(winrt::Microsoft::UI::Xaml::Controls::ImageIcon const& icon);
}
