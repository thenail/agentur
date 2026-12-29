#include "pch.h"
#include "Splitter.h"
#include <winrt/Windows.UI.Core.h>
#if __has_include("Splitter.g.cpp")
#include "Splitter.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Input;
using Windows::System::VirtualKey;

namespace winrt::Agentur::implementation
{
    namespace
    {
        /// Where it can be taken, across the line.
        constexpr double Grip = 8;
        /// What one arrow key moves it, and with Ctrl.
        constexpr double Step = 16, BigStep = 64;
    }

    Splitter::Splitter()
    {
        Controls::Grid room;
        // Hit by the pointer though nothing is drawn.
        room.Background(Media::SolidColorBrush(Windows::UI::Colors::Transparent()));
        m_bar.Style(Application::Current().Resources().Lookup(box_value(L"SplitterBar")).as<Microsoft::UI::Xaml::Style>());
        m_bar.Opacity(0);
        m_bar.IsHitTestVisible(false);
        room.Children().Append(m_bar);
        Content(room);
        IsTabStop(true);
        UseSystemFocusVisuals(false);
        Shape();

        PointerEntered([this](auto&&, PointerRoutedEventArgs const&) { m_over = true; Show(); });
        PointerExited([this](auto&&, PointerRoutedEventArgs const&) { m_over = false; Show(); });
        PointerPressed([this](auto&&, PointerRoutedEventArgs const& e)
        {
            auto point = e.GetCurrentPoint(nullptr);
            if (point.PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Mouse && !point.Properties().IsLeftButtonPressed()) return;
            if (!CapturePointer(e.Pointer())) return;
            m_dragging = true;
            m_from = point.Position();
            Show();
            e.Handled(true);
        });
        PointerMoved([this](auto&&, PointerRoutedEventArgs const& e)
        {
            if (!m_dragging) return;
            auto at = e.GetCurrentPoint(nullptr).Position();
            m_moving(*this, m_across ? at.Y - m_from.Y : at.X - m_from.X);
            e.Handled(true);
        });
        PointerReleased([this](auto&&, PointerRoutedEventArgs const& e)
        {
            if (!m_dragging) return;
            ReleasePointerCapture(e.Pointer());
            End();
            e.Handled(true);
        });
        PointerCaptureLost([this](auto&&, PointerRoutedEventArgs const&) { if (m_dragging) End(); });
        DoubleTapped([this](auto&&, DoubleTappedRoutedEventArgs const& e)
        {
            m_reset(*this, nullptr);
            e.Handled(true);
        });
        GotFocus([this](auto&&, auto&&) { m_focused = FocusState() == FocusState::Keyboard; Show(); });
        LostFocus([this](auto&&, auto&&) { m_focused = false; Show(); });
        KeyDown([this](auto&&, KeyRoutedEventArgs const& e)
        {
            auto key = e.Key();
            double sign = 0;
            if (key == (m_across ? VirtualKey::Up : VirtualKey::Left)) sign = -1;
            else if (key == (m_across ? VirtualKey::Down : VirtualKey::Right)) sign = 1;
            else if (key == VirtualKey::Enter || key == VirtualKey::Home)
            {
                m_reset(*this, nullptr);
                e.Handled(true);
                return;
            }
            if (!sign) return;
            auto ctrl = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Control);
            bool big = (ctrl & Windows::UI::Core::CoreVirtualKeyStates::Down) == Windows::UI::Core::CoreVirtualKeyStates::Down;
            m_moving(*this, sign * (big ? BigStep : Step));
            m_moved(*this, nullptr);
            e.Handled(true);
        });
    }

    void Splitter::Across(bool across)
    {
        if (m_across == across) return;
        m_across = across;
        Shape();
    }

    void Splitter::Shape()
    {
        // Half of it on each side of the line it stands on.
        ProtectedCursor(Microsoft::UI::Input::InputSystemCursor::Create(m_across ? Microsoft::UI::Input::InputSystemCursorShape::SizeNorthSouth
                                                                                 : Microsoft::UI::Input::InputSystemCursorShape::SizeWestEast));
        if (m_across)
        {
            Height(Grip);
            Width(std::numeric_limits<double>::quiet_NaN());
            VerticalAlignment(VerticalAlignment::Top);
            HorizontalAlignment(HorizontalAlignment::Stretch);
            m_bar.Height(3);
            m_bar.Width(std::numeric_limits<double>::quiet_NaN());
        }
        else
        {
            Width(Grip);
            Height(std::numeric_limits<double>::quiet_NaN());
            HorizontalAlignment(HorizontalAlignment::Left);
            VerticalAlignment(VerticalAlignment::Stretch);
            m_bar.Width(3);
            m_bar.Height(std::numeric_limits<double>::quiet_NaN());
        }
        m_bar.HorizontalAlignment(HorizontalAlignment::Stretch);
        m_bar.VerticalAlignment(VerticalAlignment::Stretch);
        if (m_across) m_bar.VerticalAlignment(VerticalAlignment::Center);
        else m_bar.HorizontalAlignment(HorizontalAlignment::Center);
    }

    void Splitter::Show()
    {
        m_bar.Opacity(m_dragging || m_focused || m_over ? 1 : 0);
    }

    void Splitter::End()
    {
        m_dragging = false;
        Show();
        m_moved(*this, nullptr);
    }
}
