#pragma once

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
}
