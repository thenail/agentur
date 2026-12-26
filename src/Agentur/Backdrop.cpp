#include "pch.h"
#include "Backdrop.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <wincodec.h>
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.UI.Composition.h>

#include "Trace.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "windowscodecs.lib")

using namespace winrt;
namespace Composition = winrt::Windows::UI::Composition;

namespace Agentur::Look
{
    namespace
    {
        /// As large as a picture is kept: it is seen through a veil.
        constexpr UINT Widest = 2560;
        /// How much the veil covers. Then secondary text has a contrast of 4.5
        /// to 1 on any picture, white or black.
        constexpr float Veil = .76f;

        com_ptr<IWICFormatConverter> Read(IWICImagingFactory* wic, std::wstring const& picture, UINT& width, UINT& height)
        {
            com_ptr<IWICBitmapDecoder> decoder;
            check_hresult(wic->CreateDecoderFromFilename(picture.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put()));
            com_ptr<IWICBitmapFrameDecode> frame;
            check_hresult(decoder->GetFrame(0, frame.put()));
            check_hresult(frame->GetSize(&width, &height));
            if (!width || !height) throw hresult_error(E_INVALIDARG);
            com_ptr<IWICBitmapSource> source = frame;
            if (auto longest = (std::max)(width, height); longest > Widest)
            {
                width = (std::max)(1u, static_cast<UINT>(static_cast<uint64_t>(width) * Widest / longest));
                height = (std::max)(1u, static_cast<UINT>(static_cast<uint64_t>(height) * Widest / longest));
                com_ptr<IWICBitmapScaler> scaler;
                check_hresult(wic->CreateBitmapScaler(scaler.put()));
                check_hresult(scaler->Initialize(frame.get(), width, height, WICBitmapInterpolationModeFant));
                source = scaler;
            }
            com_ptr<IWICFormatConverter> converter;
            check_hresult(wic->CreateFormatConverter(converter.put()));
            check_hresult(converter->Initialize(source.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
            return converter;
        }

        /// Windows' own composition, which backdrops are made with.
        Composition::Compositor const& Composer()
        {
            static Composition::Compositor const compositor = []
            {
                Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().EnsureSystemDispatcherQueue();
                return Composition::Compositor();
            }();
            return compositor;
        }

        /// Draws on the processor: it is done once for a picture, and is not
        /// lost when the graphics card is reset.
        Composition::CompositionGraphicsDevice const& Device()
        {
            static Composition::CompositionGraphicsDevice const device = []
            {
                com_ptr<ID3D11Device> d3d;
                check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr));
                com_ptr<ID2D1Factory1> d2d;
                check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put()));
                com_ptr<ID2D1Device> drawing;
                check_hresult(d2d->CreateDevice(d3d.as<IDXGIDevice>().get(), drawing.put()));
                Composition::CompositionGraphicsDevice made{ nullptr };
                check_hresult(Composer().as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateGraphicsDevice(
                    drawing.get(), reinterpret_cast<ABI::Windows::UI::Composition::ICompositionGraphicsDevice**>(put_abi(made))));
                return made;
            }();
            return device;
        }

        Composition::CompositionBrush Paint(std::wstring const& picture, bool dark)
        {
            auto wic = create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
            UINT width = 0, height = 0;
            auto pixels = Read(wic.get(), picture, width, height);
            using namespace Windows::Graphics::DirectX;
            auto surface = Device().CreateDrawingSurface({ static_cast<float>(width), static_cast<float>(height) }, DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
            auto interop = surface.as<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop>();
            com_ptr<ID2D1DeviceContext> dc;
            POINT at{};
            check_hresult(interop->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext), dc.put_void(), &at));
            auto drawn = [&]
            {
                dc->SetDpi(96, 96);
                auto place = D2D1::RectF(static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.x + width), static_cast<float>(at.y + height));
                // SolidBackgroundFillColorBase, which is Mica's too.
                auto ground = D2D1::ColorF(dark ? 0x202020 : 0xF3F3F3);
                com_ptr<ID2D1Bitmap1> bitmap;
                if (auto result = dc->CreateBitmapFromWicBitmap(pixels.get(), nullptr, bitmap.put()); FAILED(result)) return result;
                com_ptr<ID2D1SolidColorBrush> veil;
                if (auto result = dc->CreateSolidColorBrush(ground, veil.put()); FAILED(result)) return result;
                // A picture can be see-through itself.
                dc->FillRectangle(place, veil.get());
                dc->DrawBitmap(bitmap.get(), place);
                veil->SetOpacity(Veil);
                dc->FillRectangle(place, veil.get());
                return S_OK;
            }();
            check_hresult(interop->EndDraw());
            check_hresult(drawn);
            auto brush = Composer().CreateSurfaceBrush(surface);
            brush.Stretch(Composition::CompositionStretch::UniformToFill);
            return brush;
        }

        struct Backdrop : Microsoft::UI::Xaml::Media::SystemBackdropT<Backdrop>
        {
            explicit Backdrop(Composition::CompositionBrush brush) : m_brush(std::move(brush)) {}

            void OnTargetConnected(Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target, Microsoft::UI::Xaml::XamlRoot const& root)
            {
                Microsoft::UI::Xaml::Media::SystemBackdropT<Backdrop>::OnTargetConnected(target, root);
                target.SystemBackdrop(m_brush);
            }
            void OnTargetDisconnected(Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target)
            {
                Microsoft::UI::Xaml::Media::SystemBackdropT<Backdrop>::OnTargetDisconnected(target);
                target.SystemBackdrop(nullptr);
            }

        private:
            Composition::CompositionBrush m_brush;
        };
    }

    Microsoft::UI::Xaml::Media::SystemBackdrop PictureBackdrop(std::wstring const& picture, bool dark)
    {
        // The same for the next window.
        static std::wstring last;
        static bool lastDark{ false };
        static Composition::CompositionBrush brush{ nullptr };
        try
        {
            if (!brush || last != picture || lastDark != dark)
            {
                auto began = Trace::NowMs();
                brush = nullptr;
                brush = Paint(picture, dark);
                last = picture;
                lastDark = dark;
                Trace::Log(L"look: picture ready in " + std::to_wstring(std::lround(Trace::NowMs() - began)) + L" ms");
            }
            return make<Backdrop>(brush);
        }
        catch (hresult_error const& e)
        {
            Trace::Log(L"look: the picture cannot be shown: " + std::wstring(e.message()));
            return nullptr;
        }
    }

    Microsoft::UI::Xaml::Media::SystemBackdrop PlainBackdrop(uint32_t rgb)
    {
        try
        {
            return make<Backdrop>(Composer().CreateColorBrush({ 255, static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb) }));
        }
        catch (hresult_error const& e)
        {
            Trace::Log(L"look: the colour cannot be shown: " + std::wstring(e.message()));
            return nullptr;
        }
    }
}
