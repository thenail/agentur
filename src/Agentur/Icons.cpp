#include "pch.h"
#include "Icons.h"
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace Agentur::Icons
{
    using namespace winrt;
    using namespace Microsoft::UI::Xaml;

    Controls::ImageIcon Get(std::wstring_view name)
    {
        thread_local std::map<std::wstring, Media::Imaging::SvgImageSource, std::less<>> sources;
        auto source = sources.find(name);
        if (source == sources.end())
        {
            Media::Imaging::SvgImageSource made(Windows::Foundation::Uri(L"ms-appx:///Chat/icons/" + std::wstring(name) + L".svg"));
            // Enough for 20 at 300 %.
            made.RasterizePixelWidth(60);
            made.RasterizePixelHeight(60);
            source = sources.emplace(name, made).first;
        }
        Controls::ImageIcon icon;
        icon.Source(source->second);
        return icon;
    }

    static bool Moves()
    {
        static bool const moves = Windows::UI::ViewManagement::UISettings().AnimationsEnabled();
        return moves;
    }

    /// Slowly round, unless Windows' animations are off.
    static void Turn(UIElement const& icon)
    {
        if (!Moves()) return;
        auto visual = Hosting::ElementCompositionPreview::GetElementVisual(icon);
        auto turn = visual.Compositor().CreateScalarKeyFrameAnimation();
        auto even = visual.Compositor().CreateLinearEasingFunction();
        turn.InsertKeyFrame(0, 0);
        turn.InsertKeyFrame(1, 360, even);
        turn.Duration(std::chrono::milliseconds(1600));
        turn.IterationBehavior(Microsoft::UI::Composition::AnimationIterationBehavior::Forever);
        auto center = visual.Compositor().CreateExpressionAnimation(L"Vector3(this.Target.Size.X / 2, this.Target.Size.Y / 2, 0)");
        visual.StartAnimation(L"CenterPoint", center);
        visual.StartAnimation(L"RotationAngleInDegrees", turn);
    }

    Controls::IconElement Of(Core::Ui::Sign sign, bool blank)
    {
        using Core::Ui::Sign;
        // In the order of Sign, each on 16 by 16.
        static constexpr std::pair<wchar_t const*, wchar_t const*> Looks[]{
            { L"SignWaiting", L"F0 M1,8 A7,7 0 1 1 15,8 A7,7 0 1 1 1,8 Z M7,4 L9,4 9,9 7,9 Z M7,10.2 L9,10.2 9,12.2 7,12.2 Z" },
            { L"SignWorking", L"M8,1.5 A6.5,6.5 0 1 1 1.5,8 L3,8 A5,5 0 1 0 8,3 Z" },
            { L"SignQueued", L"F0 M1,8 A7,7 0 1 1 15,8 A7,7 0 1 1 1,8 Z M2.5,8 A5.5,5.5 0 1 1 13.5,8 A5.5,5.5 0 1 1 2.5,8 Z M7.25,4.4 L8.75,4.4 8.75,7.6 10.9,8.85 10.15,10.15 7.25,8.5 Z" },
            { L"SignFailed", L"F0 M1,8 A7,7 0 1 1 15,8 A7,7 0 1 1 1,8 Z M5.4,6.6 L6.6,5.4 8,6.8 9.4,5.4 10.6,6.6 9.2,8 10.6,9.4 9.4,10.6 8,9.2 6.6,10.6 5.4,9.4 6.8,8 Z" },
            { L"SignUnread", L"M3.5,8 A4.5,4.5 0 1 1 12.5,8 A4.5,4.5 0 1 1 3.5,8 Z" },
            { L"SignBackground", L"F0 M1,8 A7,7 0 1 1 15,8 A7,7 0 1 1 1,8 Z M2.5,8 A5.5,5.5 0 1 1 13.5,8 A5.5,5.5 0 1 1 2.5,8 Z M5.5,8 A2.5,2.5 0 1 1 10.5,8 A2.5,2.5 0 1 1 5.5,8 Z" },
            { L"SignNone", L"M5.5,8 A2.5,2.5 0 1 1 10.5,8 A2.5,2.5 0 1 1 5.5,8 Z" },
        };
        auto [look, shape] = Looks[static_cast<size_t>(sign)];
        bool nothing = blank && sign == Sign::None;
        Controls::PathIcon icon;
        icon.Style(Application::Current().Resources().Lookup(box_value(nothing ? L"Sign" : look)).as<Style>());
        if (!nothing) icon.Data(Markup::XamlBindingHelper::ConvertValue(xaml_typename<Media::Geometry>(), box_value(shape)).as<Media::Geometry>());
        if (sign == Sign::Working) Turn(icon);
        return icon;
    }
}
