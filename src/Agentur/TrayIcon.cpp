#include "pch.h"
#include "TrayIcon.h"
#include "Trace.h"

#include <d2d1.h>

namespace Agentur
{
    namespace
    {
        constexpr UINT CallbackMessage = WM_APP + 1;
        constexpr UINT IconId = 1;

        /// The taskbar follows "Windows mode", not "App mode" - the two are
        /// separate settings, and a white icon on a light taskbar vanishes.
        bool TaskbarIsDark()
        {
            DWORD value = 0, size = sizeof(value);
            LSTATUS status = RegGetValueW(HKEY_CURRENT_USER,
                LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
            return status == ERROR_SUCCESS && value == 0;
        }

        /// The dot's colour: the accent, in the shade Windows itself uses on
        /// a taskbar of this brightness, so it reads on either.
        D2D1_COLOR_F BadgeColor(bool darkTaskbar)
        {
            using namespace winrt::Windows::UI::ViewManagement;
            try
            {
                auto c = UISettings().GetColorValue(darkTaskbar ? UIColorType::AccentLight2 : UIColorType::AccentDark1);
                return D2D1::ColorF(c.R / 255.0f, c.G / 255.0f, c.B / 255.0f, 1.0f);
            }
            catch (winrt::hresult_error const&)
            {
                // Windows' default blue.
                return D2D1::ColorF(darkTaskbar ? 0x99EBFF : 0x005A9E);
            }
        }

        /// The logo's two bubbles and three dots (brand/mark.svg) as an
        /// outline in the taskbar's own colour, the way Windows draws its own
        /// tray symbols. In the logo's 64-unit square; brand/tray.svg is the
        /// same drawing, to look at. Change the two together.
        namespace Mark
        {
            /// A round bubble, two of the same size overlapping. Its outline
            /// runs round the circle from one angle to another - degrees
            /// clockwise from the right, y down, as in SVG - and back by way
            /// of the tail's tip, which is given from the centre.
            struct Bubble { float cx, cy, from, to, tipX, tipY; bool clockwise; };
            constexpr Bubble Front{ 24.5f, 24.5f, 112.0f, 180.0f, -19.5f, 21.0f, false };
            constexpr Bubble Back{ 39.5f, 39.5f, 68.0f, 0.0f, 19.5f, 21.0f, true };
            constexpr float Radius = 20.6f;
            /// One pixel at 16 px, as the Segoe glyphs beside it.
            constexpr float Stroke = 4.0f;
            /// Between the front bubble and the back one.
            constexpr float Gap = 3.0f;
            /// Further apart and smaller than the logo's, so that they stay
            /// three dots at 16 px.
            constexpr float Dots[] = { 16.0f, 24.5f, 33.0f };
            constexpr float DotRadius = 2.9f;
            /// What the stroke covers, to centre the drawing in the icon.
            constexpr D2D1_RECT_F Bounds{ 1.9f, 1.9f, 62.1f, 62.5f };
            /// A unit is a quarter of a pixel at 16 px; this is fine enough at 48 px too.
            constexpr float Tolerance = 0.05f;

            D2D1_POINT_2F At(Bubble const& b, float degrees)
            {
                float a = degrees * 3.14159265f / 180.0f;
                return D2D1::Point2F(b.cx + Radius * std::cos(a), b.cy + Radius * std::sin(a));
            }

            /// A new path, written by write into its sink.
            template <typename Write>
            winrt::com_ptr<ID2D1PathGeometry> Path(ID2D1Factory* d2d, Write&& write)
            {
                winrt::com_ptr<ID2D1PathGeometry> path;
                winrt::com_ptr<ID2D1GeometrySink> sink;
                if (FAILED(d2d->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put())) ||
                    FAILED(write(sink.get())) || FAILED(sink->Close()))
                    return nullptr;
                return path;
            }

            winrt::com_ptr<ID2D1PathGeometry> MakeBubble(ID2D1Factory* d2d, Bubble const& b)
            {
                return Path(d2d, [&](ID2D1GeometrySink* sink) {
                    sink->BeginFigure(At(b, b.from), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddArc(D2D1::ArcSegment(At(b, b.to), D2D1::SizeF(Radius, Radius), 0.0f,
                                                  b.clockwise ? D2D1_SWEEP_DIRECTION_CLOCKWISE
                                                              : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                                  D2D1_ARC_SIZE_LARGE));
                    sink->AddLine(D2D1::Point2F(b.cx + b.tipX, b.cy + b.tipY));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    return S_OK;
                });
            }

            /// The back bubble's outline, less the front bubble and a gap
            /// round it, so the front one is seen to be in front.
            winrt::com_ptr<ID2D1PathGeometry> MakeBackOutline(ID2D1Factory* d2d, ID2D1Geometry* front,
                                                              ID2D1Geometry* back, ID2D1StrokeStyle* round)
            {
                auto widen = [&](ID2D1Geometry* g, float width) {
                    return Path(d2d, [&](ID2D1GeometrySink* sink) {
                        return g->Widen(width, round, nullptr, Tolerance, sink);
                    });
                };
                auto combine = [&](ID2D1Geometry* a, ID2D1Geometry* b, D2D1_COMBINE_MODE mode) {
                    return Path(d2d, [&](ID2D1GeometrySink* sink) {
                        return a->CombineWithGeometry(b, mode, nullptr, Tolerance, sink);
                    });
                };

                auto ring = widen(front, Stroke + 2 * Gap);
                auto outline = widen(back, Stroke);
                if (!ring || !outline) return nullptr;
                auto cut = combine(ring.get(), front, D2D1_COMBINE_MODE_UNION);
                if (!cut) return nullptr;
                return combine(outline.get(), cut.get(), D2D1_COMBINE_MODE_EXCLUDE);
            }
        }

        /// Draws the mark onto the DIB selected into dc, which starts fully
        /// transparent. Direct2D, as XAML draws the in-app icons, for the same
        /// smooth edges; GDI draws hard, stair-stepped ones at icon sizes.
        bool DrawMark(HDC dc, int size, bool light)
        {
            winrt::com_ptr<ID2D1Factory> d2d;
            if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put())))
                return false;

            // One pixel per DIP: the icon is already sized in real pixels.
            // Premultiplied, which is exactly what an alpha icon wants.
            // Software: a hardware target would bring Direct3D and the GPU
            // driver into the tray process, and keep them there, for sixteen
            // pixels drawn a few times a day.
            auto properties = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f, 96.0f);

            winrt::com_ptr<ID2D1DCRenderTarget> target;
            RECT rect{ 0, 0, size, size };
            if (FAILED(d2d->CreateDCRenderTarget(&properties, target.put())) ||
                FAILED(target->BindDC(dc, &rect)))
                return false;

            winrt::com_ptr<ID2D1SolidColorBrush> brush;
            float tone = light ? 1.0f : 0.0f;
            if (FAILED(target->CreateSolidColorBrush(D2D1::ColorF(tone, tone, tone, 1.0f), brush.put())))
                return false;

            winrt::com_ptr<ID2D1StrokeStyle> round;
            if (FAILED(d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                          D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                                              nullptr, 0, round.put())))
                return false;

            auto front = Mark::MakeBubble(d2d.get(), Mark::Front);
            auto back = Mark::MakeBubble(d2d.get(), Mark::Back);
            if (!front || !back) return false;
            auto backOutline = Mark::MakeBackOutline(d2d.get(), front.get(), back.get(), round.get());
            if (!backOutline) return false;

            auto const& b = Mark::Bounds;
            float scale = size / (b.right - b.left);
            target->BeginDraw();
            target->Clear(D2D1::ColorF(0, 0, 0, 0));
            target->SetTransform(D2D1::Matrix3x2F::Translation(-(b.left + b.right) / 2, -(b.top + b.bottom) / 2) *
                                 D2D1::Matrix3x2F::Scale(scale, scale) *
                                 D2D1::Matrix3x2F::Translation(size / 2.0f, size / 2.0f));

            target->FillGeometry(backOutline.get(), brush.get());
            target->DrawGeometry(front.get(), brush.get(), Mark::Stroke, round.get());
            for (float x : Mark::Dots)
                target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, Mark::Front.cy), Mark::DotRadius, Mark::DotRadius),
                                    brush.get());

            return SUCCEEDED(target->EndDraw());
        }

        /// The dot, bottom right where Windows puts its own badges.
        /// The glyph is first cut away in a ring round it, so the dot stays a
        /// separate mark rather than a blob on the glyph's corner. A DC
        /// render target cannot draw "nothing", so the ring is cleared in the
        /// bitmap itself - with a soft edge, to match the antialiased dot.
        bool DrawBadge(HDC dc, uint32_t* pixels, int size, bool light)
        {
            float radius = size * 0.22f;
            float ring = std::max(1.0f, size / 16.0f);
            float cx = size - radius, cy = size - radius;

            for (int y = 0; y < size; ++y)
            {
                for (int x = 0; x < size; ++x)
                {
                    float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                    float keep = std::clamp(std::sqrt(dx * dx + dy * dy) - (radius + ring), 0.0f, 1.0f);
                    if (keep >= 1.0f) continue;

                    // Premultiplied: every channel scales with the alpha.
                    auto& p = pixels[y * size + x];
                    uint32_t scaled = 0;
                    for (int shift = 0; shift < 32; shift += 8)
                        scaled |= static_cast<uint32_t>(((p >> shift) & 0xFF) * keep + 0.5f) << shift;
                    p = scaled;
                }
            }

            winrt::com_ptr<ID2D1Factory> d2d;
            if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put())))
                return false;

            auto properties = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f, 96.0f);

            winrt::com_ptr<ID2D1DCRenderTarget> target;
            RECT rect{ 0, 0, size, size };
            winrt::com_ptr<ID2D1SolidColorBrush> dot;
            if (FAILED(d2d->CreateDCRenderTarget(&properties, target.put())) ||
                FAILED(target->BindDC(dc, &rect)) ||
                FAILED(target->CreateSolidColorBrush(BadgeColor(light), dot.put())))
                return false;

            target->BeginDraw();
            target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), dot.get());

            return SUCCEEDED(target->EndDraw());
        }
    }

    HICON CreateTrayIcon(int size, bool badge)
    {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
        bmi.bmiHeader.biWidth = size;
        bmi.bmiHeader.biHeight = -size; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP color = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ oldBitmap = SelectObject(dc, color);

        bool dark = TaskbarIsDark();
        if (!DrawMark(dc, size, dark))
            Trace::Log(L"tray: could not draw the icon");

        // GDI may still hold drawing for the DIB; it must land before the
        // pixels are touched directly.
        GdiFlush();
        if (badge && !DrawBadge(dc, static_cast<uint32_t*>(bits), size, dark))
            Trace::Log(L"tray: could not draw the badge");

        SelectObject(dc, oldBitmap);
        DeleteDC(dc);

        HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
        ICONINFO info{ TRUE, 0, 0, mask, color };
        HICON icon = CreateIconIndirect(&info);

        DeleteObject(mask);
        DeleteObject(color);
        return icon;
    }

    TrayIcon::TrayIcon(std::function<void()> clicked, std::function<void()> rightClicked)
        : m_tip(L"Agentur"), m_clicked(std::move(clicked)), m_rightClicked(std::move(rightClicked))
    {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Agentur.Tray";
        RegisterClassExW(&wc);

        // A hidden top-level window rather than a message-only one: only
        // top-level windows hear the theme and accent-colour broadcasts the
        // icon has to be redrawn for.
        m_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Agentur", WS_POPUP, 0, 0, 0, 0,
                                 nullptr, nullptr, wc.hInstance, this);

        // Explorer restarting drops every tray icon; it broadcasts this
        // message so owners can add theirs back.
        m_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

        Add();
    }

    TrayIcon::~TrayIcon()
    {
        NOTIFYICONDATAW data{ sizeof(data) };
        data.hWnd = m_hwnd;
        data.uID = IconId;
        Shell_NotifyIconW(NIM_DELETE, &data);

        if (m_icon) DestroyIcon(m_icon);
        if (m_hwnd) DestroyWindow(m_hwnd);
    }

    HICON TrayIcon::MakeIcon() const
    {
        return CreateTrayIcon(GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem()), m_badge);
    }

    void TrayIcon::SetBadge(bool badge, std::wstring const& tip)
    {
        if (badge == m_badge && tip == m_tip) return;
        m_badge = badge;
        m_tip = tip;
        Update();
    }

    void TrayIcon::Update()
    {
        HICON previous = m_icon;
        m_icon = MakeIcon();

        NOTIFYICONDATAW data{ sizeof(data) };
        data.hWnd = m_hwnd;
        data.uID = IconId;
        data.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        data.hIcon = m_icon;
        wcsncpy_s(data.szTip, m_tip.c_str(), _TRUNCATE);

        if (Shell_NotifyIconW(NIM_MODIFY, &data))
        {
            // The shell keeps its own copy; the old handle would otherwise
            // leak one per new message.
            if (previous) DestroyIcon(previous);
        }
        else
        {
            // The update failed, so the tray still holds the old handle.
            DestroyIcon(m_icon);
            m_icon = previous;
        }
    }

    void TrayIcon::Add()
    {
        if (m_icon) DestroyIcon(m_icon);
        m_icon = MakeIcon();

        NOTIFYICONDATAW data{ sizeof(data) };
        data.hWnd = m_hwnd;
        data.uID = IconId;
        data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        data.uCallbackMessage = CallbackMessage;
        data.hIcon = m_icon;
        wcsncpy_s(data.szTip, m_tip.c_str(), _TRUNCATE);

        Shell_NotifyIconW(NIM_ADD, &data);

        data.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data);
    }

    LRESULT CALLBACK TrayIcon::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE)
        {
            auto create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }

        auto self = reinterpret_cast<TrayIcon*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (!self)
            return DefWindowProcW(hwnd, message, wParam, lParam);

        if (message == CallbackMessage)
        {
            // NOTIFYICON_VERSION_4: the event is in the low word of lParam.
            switch (LOWORD(lParam))
            {
            case NIN_SELECT:
            case NIN_KEYSELECT:
                Trace::Log(L"tray: click");
                if (self->m_clicked) self->m_clicked();
                break;
            case WM_CONTEXTMENU:
                Trace::Log(L"tray: right-click");
                if (self->m_rightClicked) self->m_rightClicked();
                break;
            }
            return 0;
        }

        if (message == WM_HOTKEY)
        {
            if (self->Pressed) self->Pressed();
            return 0;
        }

        if (message == self->m_taskbarCreated)
        {
            self->Add();
            return 0;
        }

        if (message == WM_POWERBROADCAST && wParam == PBT_APMRESUMEAUTOMATIC)
        {
            Trace::Log(L"power: resumed");
            if (self->Resumed) self->Resumed();
            return TRUE;
        }

        // Light or dark taskbar, or a new accent colour for the dot.
        bool themeChanged = message == WM_SETTINGCHANGE && lParam &&
                            wcscmp(reinterpret_cast<wchar_t const*>(lParam), L"ImmersiveColorSet") == 0;
        if (themeChanged || message == WM_DWMCOLORIZATIONCOLORCHANGED)
        {
            Trace::Log(L"tray: theme changed - repainting");
            self->Update();
            return 0;
        }

        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}
