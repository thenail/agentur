#pragma once

#include "Splitter.g.h"

namespace winrt::Agentur::implementation
{
    /// Thin and see-through over the line it moves, which is drawn by the
    /// parts beside it. The pointer turns into arrows over it, and an accent
    /// bar shows while it is dragged or has the keyboard.
    struct Splitter : SplitterT<Splitter>
    {
        Splitter();

        bool Across() const { return m_across; }
        void Across(bool across);

        event_token Moving(Windows::Foundation::TypedEventHandler<Agentur::Splitter, double> const& handler) { return m_moving.add(handler); }
        void Moving(event_token const& token) noexcept { m_moving.remove(token); }
        event_token Moved(Windows::Foundation::TypedEventHandler<Agentur::Splitter, IInspectable> const& handler) { return m_moved.add(handler); }
        void Moved(event_token const& token) noexcept { m_moved.remove(token); }
        event_token Reset(Windows::Foundation::TypedEventHandler<Agentur::Splitter, IInspectable> const& handler) { return m_reset.add(handler); }
        void Reset(event_token const& token) noexcept { m_reset.remove(token); }

    private:
        void Shape();
        void Show();
        void End();

        bool m_across{ false };
        bool m_dragging{ false };
        bool m_over{ false };
        bool m_focused{ false };
        Windows::Foundation::Point m_from{};
        Microsoft::UI::Xaml::Shapes::Rectangle m_bar;
        event<Windows::Foundation::TypedEventHandler<Agentur::Splitter, double>> m_moving;
        event<Windows::Foundation::TypedEventHandler<Agentur::Splitter, IInspectable>> m_moved;
        event<Windows::Foundation::TypedEventHandler<Agentur::Splitter, IInspectable>> m_reset;
    };
}

namespace winrt::Agentur::factory_implementation
{
    struct Splitter : SplitterT<Splitter, implementation::Splitter>
    {
    };
}
