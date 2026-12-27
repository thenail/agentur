#pragma once

#include <string_view>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include "Ui/MainModel.h"

/// The coloured icons (third_party\fluent-icons), named after what they stand
/// for. The chat page has the same ones.
namespace Agentur::Icons
{
    winrt::Microsoft::UI::Xaml::Controls::ImageIcon Get(std::wstring_view name);

    /// How a conversation is, in a shape and a colour of its own (App.xaml). For
    /// one with nothing to tell a faint dot, or with blank only its room.
    winrt::Microsoft::UI::Xaml::Controls::IconElement Of(Core::Ui::Sign sign, bool blank);
}
