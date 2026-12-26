#include "pch.h"
#include "Native/Pictures.h"
#include <wincodec.h>
#include "Agents/Message.h"
#include "Settings.h"
#pragma comment(lib, "windowscodecs.lib")

namespace Agentur::Native::Pictures
{
    namespace
    {
        constexpr UINT Longest = 2000;
        /// Five megabytes as base64 is the most Claude takes.
        constexpr long long MostBytes = 3'600'000;

        long long SizeOf(std::wstring const& path)
        {
            WIN32_FILE_ATTRIBUTE_DATA about{};
            if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &about)) return 0;
            return static_cast<long long>(about.nFileSizeHigh) << 32 | about.nFileSizeLow;
        }

        bool Save(IWICImagingFactory* factory, IWICBitmapSource* source, std::wstring const& path, GUID const& kind, GUID format)
        {
            winrt::com_ptr<IWICStream> stream;
            winrt::com_ptr<IWICBitmapEncoder> encoder;
            winrt::com_ptr<IWICBitmapFrameEncode> frame;
            winrt::com_ptr<IWICFormatConverter> converted;
            return SUCCEEDED(factory->CreateFormatConverter(converted.put())) &&
                   SUCCEEDED(converted->Initialize(source, format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
                   SUCCEEDED(factory->CreateStream(stream.put())) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                   SUCCEEDED(factory->CreateEncoder(kind, nullptr, encoder.put())) && SUCCEEDED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) &&
                   SUCCEEDED(encoder->CreateNewFrame(frame.put(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                   SUCCEEDED(frame->WriteSource(converted.get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
        }

        /// How a camera was held.
        WICBitmapTransformOptions Turned(IWICBitmapFrameDecode* frame)
        {
            winrt::com_ptr<IWICMetadataQueryReader> about;
            PROPVARIANT value{};
            if (FAILED(frame->GetMetadataQueryReader(about.put())) || FAILED(about->GetMetadataByName(L"/app1/ifd/{ushort=274}", &value))) return WICBitmapTransformRotate0;
            auto turned = value.vt == VT_UI2 ? value.uiVal : 1;
            PropVariantClear(&value);
            return turned == 3 ? WICBitmapTransformRotate180 : turned == 6 ? WICBitmapTransformRotate90 : turned == 8 ? WICBitmapTransformRotate270 : WICBitmapTransformRotate0;
        }
    }

    bool IsPicture(std::wstring_view path)
    {
        auto dot = path.find_last_of(L'.');
        if (dot == std::wstring_view::npos) return false;
        std::wstring ending(path.substr(dot + 1));
        for (auto each : { L"png", L"jpg", L"jpeg", L"gif", L"webp", L"bmp", L"tif", L"tiff" })
            if (_wcsicmp(ending.c_str(), each) == 0) return true;
        return false;
    }

    std::wstring NewPath(wchar_t const* ending)
    {
        auto folder = Core::AppSettings::AttachmentsDirectory();
        CreateDirectoryW(Core::AppSettings::DefaultDirectory().c_str(), nullptr);
        CreateDirectoryW(folder.c_str(), nullptr);
        GUID id{};
        wchar_t name[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40)) return {};
        return folder + L"\\" + std::wstring(name + 1, 36) + ending;
    }

    std::optional<std::wstring> Prepare(std::wstring const& path)
    {
        auto factory = winrt::try_create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
        winrt::com_ptr<IWICBitmapDecoder> decoder;
        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        UINT width = 0, height = 0;
        if (!factory || FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put())) ||
            FAILED(decoder->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&width, &height)) || !width || !height)
            return std::nullopt;

        GUID kind{};
        decoder->GetContainerFormat(&kind);
        auto turned = Turned(frame.get());
        std::pair<GUID, wchar_t const*> const taken[]{ { GUID_ContainerFormatPng, L".png" }, { GUID_ContainerFormatJpeg, L".jpg" }, { GUID_ContainerFormatGif, L".gif" }, { GUID_ContainerFormatWebp, L".webp" } };
        for (auto const& [format, ending] : taken)
            if (kind == format && turned == WICBitmapTransformRotate0 && (std::max)(width, height) <= Longest && SizeOf(path) <= MostBytes)
            {
                auto copy = NewPath(ending);
                if (CopyFileW(path.c_str(), copy.c_str(), TRUE)) return copy;
            }

        winrt::com_ptr<IWICBitmapSource> source = frame;
        if (auto most = (std::max)(width, height); most > Longest)
        {
            winrt::com_ptr<IWICBitmapScaler> scaler;
            auto part = static_cast<double>(Longest) / most;
            auto of = [part](UINT length) { return (std::max)(1u, static_cast<UINT>(std::lround(length * part))); };
            if (FAILED(factory->CreateBitmapScaler(scaler.put())) || FAILED(scaler->Initialize(source.get(), of(width), of(height), WICBitmapInterpolationModeFant))) return std::nullopt;
            source = scaler;
        }
        if (turned != WICBitmapTransformRotate0)
        {
            winrt::com_ptr<IWICBitmapFlipRotator> rotator;
            winrt::com_ptr<IWICBitmap> whole;
            // Turning asks for the pixels in an order that a decoder is slow at.
            if (FAILED(factory->CreateBitmapFromSource(source.get(), WICBitmapCacheOnLoad, whole.put())) || FAILED(factory->CreateBitmapFlipRotator(rotator.put())) ||
                FAILED(rotator->Initialize(whole.get(), turned)))
                return std::nullopt;
            source = rotator;
        }
        // A photograph is many times larger as a .png.
        if (kind != GUID_ContainerFormatJpeg)
        {
            auto made = NewPath(L".png");
            if (Save(factory.get(), source.get(), made, GUID_ContainerFormatPng, GUID_WICPixelFormat32bppBGRA) && SizeOf(made) <= MostBytes) return made;
            DeleteFileW(made.c_str());
        }
        auto made = NewPath(L".jpg");
        if (Save(factory.get(), source.get(), made, GUID_ContainerFormatJpeg, GUID_WICPixelFormat24bppBGR) && SizeOf(made) <= MostBytes) return made;
        DeleteFileW(made.c_str());
        return std::nullopt;
    }
}
