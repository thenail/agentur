#include "pch.h"
#include "Icons.h"
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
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

    void Breathe(UIElement const& element)
    {
        if (!Moves()) return;
        auto visual = Hosting::ElementCompositionPreview::GetElementVisual(element);
        auto breathe = visual.Compositor().CreateScalarKeyFrameAnimation();
        breathe.InsertKeyFrame(0, 1);
        breathe.InsertKeyFrame(.5f, .35f);
        breathe.InsertKeyFrame(1, 1);
        breathe.Duration(std::chrono::seconds(2));
        breathe.IterationBehavior(Microsoft::UI::Composition::AnimationIterationBehavior::Forever);
        visual.StartAnimation(L"Opacity", breathe);
    }

    void Turn(Controls::ImageIcon const& icon)
    {
        if (!Moves()) return;
        auto visual = Hosting::ElementCompositionPreview::GetElementVisual(icon);
        auto turn = visual.Compositor().CreateScalarKeyFrameAnimation();
        auto even = visual.Compositor().CreateLinearEasingFunction();
        turn.InsertKeyFrame(0, 0);
        turn.InsertKeyFrame(1, 360, even);
        turn.Duration(std::chrono::seconds(3));
        turn.IterationBehavior(Microsoft::UI::Composition::AnimationIterationBehavior::Forever);
        auto center = visual.Compositor().CreateExpressionAnimation(L"Vector3(this.Target.Size.X / 2, this.Target.Size.Y / 2, 0)");
        visual.StartAnimation(L"CenterPoint", center);
        visual.StartAnimation(L"RotationAngleInDegrees", turn);
    }
}
