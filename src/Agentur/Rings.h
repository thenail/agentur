#pragma once

#include <algorithm>
#include <cmath>

namespace Agentur::Rings
{
    /// WinUI draws a ring that got its value before it was on the screen as
    /// full, until the value is another. So it is given again once it is there.
    inline void Heed(winrt::Microsoft::UI::Xaml::Controls::ProgressRing const& ring)
    {
        ring.SizeChanged([](winrt::Windows::Foundation::IInspectable const& sender, auto&&)
        {
            auto ring = sender.as<winrt::Microsoft::UI::Xaml::Controls::ProgressRing>();
            ring.DispatcherQueue().TryEnqueue(winrt::Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [ring]
            {
                double value = ring.Value();
                ring.Value(value > 50 ? 0 : 100);
                ring.Value(value);
            });
        });
    }

    /// How much is used, as an arc from the top, clockwise, over a RingTrack.
    /// Drawn here and not with a ProgressRing: that one plays an animation to
    /// its value, and when the value came while it could not play it shows the
    /// ring full, and stays so while the value is the same (a plan's for hours).
    /// The size and thickness are the Path's Width and StrokeThickness.
    inline void Draw(winrt::Microsoft::UI::Xaml::Shapes::Path const& arc, double percent)
    {
        using namespace winrt::Microsoft::UI::Xaml::Media;
        double turn = (std::clamp)(percent, 0.0, 100.0) / 100;
        if (!(turn > 0))
        {
            arc.Data(nullptr);
            return;
        }
        double middle = arc.Width() / 2;
        double radius = middle - arc.StrokeThickness() / 2;
        PathFigure figure;
        figure.IsClosed(false);
        figure.IsFilled(false);
        figure.StartPoint({ static_cast<float>(middle), static_cast<float>(middle - radius) });
        auto to = [&](double at)
        {
            double angle = at * 2 * 3.14159265358979;
            ArcSegment segment;
            segment.Point({ static_cast<float>(middle + radius * std::sin(angle)), static_cast<float>(middle - radius * std::cos(angle)) });
            segment.Size({ static_cast<float>(radius), static_cast<float>(radius) });
            segment.SweepDirection(winrt::Microsoft::UI::Xaml::Media::SweepDirection::Clockwise);
            figure.Segments().Append(segment);
        };
        // In two halves past the middle, so that a whole ring does not end where it starts.
        if (turn > 0.5) to(0.5);
        to(turn);
        PathGeometry geometry;
        geometry.Figures().Append(figure);
        arc.Data(geometry);
    }
}
