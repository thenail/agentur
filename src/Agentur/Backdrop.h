#pragma once

#include <string>

namespace Agentur::Look
{
    /// A picture behind a window, in Mica's place: it fills the window, under
    /// a veil that lets some of it through. As the window's own backdrop it
    /// is behind the pages too - they are holes in what WinUI draws, and
    /// show nothing that is among the controls. Null if the picture cannot
    /// be read.
    winrt::Microsoft::UI::Xaml::Media::SystemBackdrop PictureBackdrop(std::wstring const& picture, bool dark);
    /// One colour, 0xRRGGBB, in the same place.
    winrt::Microsoft::UI::Xaml::Media::SystemBackdrop PlainBackdrop(uint32_t rgb);
}
