#include "pch.h"
#include "Panel/PanelView.h"

#include <shlwapi.h>

#include "CommandLine.h"
#include "Strings.h"

#pragma comment(lib, "shlwapi.lib")

namespace Agentur::Panel
{
    namespace
    {
        D2D1_COLOR_F Argb(uint32_t value)
        {
            return D2D1::ColorF(((value >> 16) & 0xFF) / 255.0f, ((value >> 8) & 0xFF) / 255.0f, (value & 0xFF) / 255.0f,
                                ((value >> 24) & 0xFF) / 255.0f);
        }

        D2D1_COLOR_F System(int index)
        {
            auto c = GetSysColor(index);
            return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, 1.0f);
        }

        D2D1_COLOR_F Faded(D2D1_COLOR_F c, float opacity)
        {
            c.a *= opacity;
            return c;
        }

        /// Fluent's colours, by the names WinUI gives them, for the theme.
        struct Palette
        {
            D2D1_COLOR_F Surface, Backdrop, Divider;
            D2D1_COLOR_F Primary, Secondary, Strong;
            // The dots, as the window's (App.xaml), and text on the accent.
            D2D1_COLOR_F Accent, OnAccent, Orange, Green, Red;
            // A row is a Button: ControlFill on hover; those at the top are subtle.
            D2D1_COLOR_F RowHover, RowPressed, SubtleHover, SubtlePressed;
            D2D1_COLOR_F FocusOuter, FocusInner;
            // High contrast: what is hovered is drawn in the highlight.
            bool HoverInverts{ false };
            D2D1_COLOR_F HoverText;
        };

        Palette PaletteOf(Theme const& theme)
        {
            Palette p{};
            if (theme.HighContrast)
            {
                p.Surface = p.Backdrop = System(COLOR_WINDOW);
                p.Divider = p.Primary = p.Secondary = p.Strong = p.Green = p.Red = System(COLOR_WINDOWTEXT);
                p.Accent = p.Orange = System(COLOR_HIGHLIGHT);
                p.OnAccent = System(COLOR_HIGHLIGHTTEXT);
                p.RowHover = p.RowPressed = p.SubtleHover = p.SubtlePressed = System(COLOR_HIGHLIGHT);
                p.FocusOuter = System(COLOR_WINDOWTEXT);
                p.FocusInner = System(COLOR_WINDOW);
                p.HoverInverts = true;
                p.HoverText = System(COLOR_HIGHLIGHTTEXT);
                return p;
            }
            // The surface over the acrylic, as the WinUI panel's brushes had
            // it (App.xaml: SolidBackgroundFillColorBase and Secondary at
            // 88%) - whole where there is no acrylic to see through.
            float over = theme.Translucent ? 0.88f : 1.0f;
            if (theme.Dark)
            {
                p.Surface = Faded(Argb(0xFF202020), over);
                p.Backdrop = Argb(0xFF2C2C2C);
                p.Divider = Argb(0x15FFFFFF);
                p.Primary = Argb(0xFFFFFFFF);
                p.Secondary = Argb(0xC5FFFFFF);
                p.Orange = Argb(0xFFE07F56);
                p.Green = Argb(0xFF7CCB7C);
                p.Red = Argb(0xFFFF99A4);
                p.OnAccent = Argb(0xFF000000);
                p.Strong = Argb(0x8BFFFFFF);
                p.RowHover = Argb(0x15FFFFFF);
                p.RowPressed = Argb(0x08FFFFFF);
                p.SubtleHover = Argb(0x0FFFFFFF);
                p.SubtlePressed = Argb(0x0AFFFFFF);
                p.FocusOuter = Argb(0xFFFFFFFF);
                p.FocusInner = Argb(0xB3000000);
            }
            else
            {
                p.Surface = Faded(Argb(0xFFF3F3F3), over);
                p.Backdrop = Argb(0xFFE4E4E4);
                p.Divider = Argb(0x0F000000);
                p.Primary = Argb(0xE4000000);
                p.Secondary = Argb(0x9E000000);
                p.Orange = Argb(0xFFD9622B);
                p.Green = Argb(0xFF2E9E4F);
                p.Red = Argb(0xFFC42B1C);
                p.OnAccent = Argb(0xFFFFFFFF);
                p.Strong = Argb(0x72000000);
                p.RowHover = Argb(0x80F9F9F9);
                p.RowPressed = Argb(0x4DF9F9F9);
                p.SubtleHover = Argb(0x09000000);
                p.SubtlePressed = Argb(0x06000000);
                p.FocusOuter = Argb(0xE4000000);
                p.FocusInner = Argb(0xB3FFFFFF);
            }
            p.Accent = theme.Accent;
            return p;
        }

        constexpr float Outer = 4;          // round the rows
        constexpr float Top = 8;            // above the title and its buttons
        constexpr float Bottom = 8;
        constexpr float RowPadding = 12;    // in a row, left and right
        constexpr float RowInset = 9;       // ... above and below
        constexpr float DotSize = 9, DotGap = 9;
        constexpr float ButtonSize = 32;    // those at the top
        constexpr float AnswerHeight = 28, AnswerPadding = 12, AnswerGap = 8;
        constexpr float Radius = 4;
        /// More of a request than this is read in the chat.
        constexpr int MostLines = 5;

        // Quick Settings' gear: Fluent System Icons' ic_fluent_settings_20_regular.
        constexpr wchar_t GearSvg[] =
            L"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 20 20'><path d='M1.91099 7.38266C2.28028 6.24053 "
            L"2.88863 5.19213 3.69133 4.30364C3.82707 4.15339 4.04002 4.09984 4.23069 4.16802L6.14897 4.85392C6.66905 "
            L"5.03977 7.24131 4.76883 7.42716 4.24875C7.44544 4.19762 7.45952 4.14507 7.46925 4.09173L7.83471 "
            L"2.08573C7.87104 1.88627 8.02422 1.7285 8.22251 1.6863C8.8027 1.5628 9.39758 1.5 10.0003 1.5C10.6026 1.5 "
            L"11.1971 1.56273 11.7769 1.68607C11.9752 1.72824 12.1284 1.88591 12.1648 2.08529L12.5313 4.09165C12.6303 "
            L"4.63497 13.1511 4.9951 13.6944 4.89601C13.7479 4.88627 13.8004 4.87219 13.8515 4.85395L15.7698 "
            L"4.16802C15.9605 4.09984 16.1734 4.15339 16.3092 4.30364C17.1119 5.19213 17.7202 6.24053 18.0895 "
            L"7.38266C18.1518 7.57534 18.0918 7.78658 17.9374 7.91764L16.3825 9.23773C15.9615 9.5952 15.9101 10.2263 "
            L"16.2675 10.6473C16.3027 10.6887 16.3411 10.7271 16.3825 10.7623L17.9374 12.0824C18.0918 12.2134 18.1518 "
            L"12.4247 18.0895 12.6173C17.7202 13.7595 17.1119 14.8079 16.3092 15.6964C16.1734 15.8466 15.9605 15.9002 "
            L"15.7698 15.832L13.8515 15.1461C13.3315 14.9602 12.7592 15.2312 12.5733 15.7512C12.5551 15.8024 12.541 "
            L"15.8549 12.5312 15.9085L12.1648 17.9147C12.1284 18.1141 11.9752 18.2718 11.7769 18.3139C11.1971 18.4373 "
            L"10.6026 18.5 10.0003 18.5C9.39758 18.5 8.8027 18.4372 8.22251 18.3137C8.02422 18.2715 7.87104 18.1137 "
            L"7.83471 17.9143L7.46926 15.9084C7.37018 15.365 6.8494 15.0049 6.30608 15.104C6.25265 15.1137 6.20011 "
            L"15.1278 6.14906 15.1461L4.23069 15.832C4.04002 15.9002 3.82707 15.8466 3.69133 15.6964C2.88863 14.8079 "
            L"2.28028 13.7595 1.91099 12.6173C1.84869 12.4247 1.90876 12.2134 2.06313 12.0824L3.61798 10.7623C4.03897 "
            L"10.4048 4.09046 9.77373 3.73299 9.35274C3.69784 9.31135 3.65937 9.27288 3.618 9.23775L2.06313 "
            L"7.91764C1.90876 7.78658 1.84869 7.57534 1.91099 7.38266ZM2.97154 7.37709L4.26523 8.47546C4.34803 8.54576 "
            L"4.42496 8.62269 4.49526 8.70548C5.2102 9.54746 5.10721 10.8096 4.26521 11.5246L2.97154 12.6229C3.26359 "
            L"13.4051 3.68504 14.1322 4.21648 14.7751L5.81246 14.2044C5.91473 14.1679 6.01982 14.1397 6.12667 "
            L"14.1202C7.21332 13.922 8.25487 14.6423 8.45305 15.729L8.75702 17.3975C9.16489 17.4655 9.58024 17.5 "
            L"10.0003 17.5C10.42 17.5 10.8351 17.4656 11.2427 17.3976L11.5475 15.7289C11.567 15.6221 11.5951 15.517 "
            L"11.6317 15.4147C12.0034 14.3746 13.1479 13.8327 14.1881 14.2044L15.784 14.7751C16.3155 14.1322 16.7369 "
            L"13.4051 17.029 12.6229L15.7353 11.5245C15.6525 11.4542 15.5756 11.3773 15.5053 11.2945C14.7903 10.4525 "
            L"14.8933 9.1904 15.7353 8.47544L17.029 7.37709C16.7369 6.59486 16.3155 5.86783 15.784 5.22494L14.1881 "
            L"5.79559C14.0858 5.83214 13.9807 5.8603 13.8738 5.87979C12.7872 6.07796 11.7456 5.3577 11.5475 "
            L"4.27119L11.2427 2.60235C10.8351 2.53443 10.42 2.5 10.0003 2.5C9.58024 2.5 9.16489 2.53448 8.75702 "
            L"2.60249L8.45304 4.27105C8.43355 4.37791 8.40539 4.48299 8.36884 4.58527C7.99714 5.62542 6.8526 6.1673 "
            L"5.81237 5.79556L4.21648 5.22494C3.68504 5.86783 3.26359 6.59486 2.97154 7.37709ZM7.50026 10C7.50026 "
            L"8.61929 8.61954 7.5 10.0003 7.5C11.381 7.5 12.5003 8.61929 12.5003 10C12.5003 11.3807 11.381 12.5 10.0003 "
            L"12.5C8.61954 12.5 7.50026 11.3807 7.50026 10ZM8.50026 10C8.50026 10.8284 9.17183 11.5 10.0003 "
            L"11.5C10.8287 11.5 11.5003 10.8284 11.5003 10C11.5003 9.17157 10.8287 8.5 10.0003 8.5C9.17183 8.5 8.50026 "
            L"9.17157 8.50026 10Z'/></svg>";

        winrt::com_ptr<IStream> StreamOf(void const* data, size_t bytes)
        {
            winrt::com_ptr<IStream> stream;
            stream.attach(SHCreateMemStream(static_cast<BYTE const*>(data), static_cast<UINT>(bytes)));
            return stream;
        }

        bool HasFamily(IDWriteFontCollection* fonts, wchar_t const* name)
        {
            UINT32 index = 0;
            BOOL exists = FALSE;
            return fonts && SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists;
        }

        D2D1_RECT_F Offset(D2D1_RECT_F r, float dy) { return { r.left, r.top + dy, r.right, r.bottom + dy }; }
        bool Contains(D2D1_RECT_F r, D2D1_POINT_2F p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }
    }

    // ------------------------------------------------------------ content and theme

    bool Content::operator==(Content const& other) const
    {
        return std::equal(Lines.begin(), Lines.end(), other.Lines.begin(), other.Lines.end(), [](Line const& a, Line const& b)
        {
            return a.Second == b.Second && a.Of.Is == b.Of.Is && a.Of.Id == b.Of.Id && a.Of.Title == b.Of.Title && a.Of.Project == b.Of.Project &&
                   a.Of.Asks == b.Of.Asks && a.Of.Failed == b.Of.Failed;
        });
    }

    namespace
    {
        std::optional<Core::WindowsTheme> s_chosen;
    }

    void Choose(std::optional<Core::WindowsTheme> theme) { s_chosen = std::move(theme); }

    Theme CurrentTheme()
    {
        Theme theme;
        HIGHCONTRASTW contrast{ sizeof(contrast) };
        theme.HighContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                             (contrast.dwFlags & HCF_HIGHCONTRASTON);

        // The app's theme is Windows' app mode, as WinUI's is - or --theme's.
        DWORD light = 1, size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        theme.Dark = light == 0;
        if (s_chosen && s_chosen->Dark) theme.Dark = *s_chosen->Dark;
        if (auto forced = CommandLine::Value(L"--theme"))
        {
            if (_wcsicmp(forced->c_str(), L"dark") == 0) theme.Dark = true;
            if (_wcsicmp(forced->c_str(), L"light") == 0) theme.Dark = false;
        }

        try
        {
            using namespace winrt::Windows::UI::ViewManagement;
            UISettings ui;
            theme.Translucent = ui.AdvancedEffectsEnabled();
            // AccentFillColorDefault: the accent a step darker in light,
            // two lighter in dark.
            auto c = ui.GetColorValue(theme.Dark ? UIColorType::AccentLight2 : UIColorType::AccentDark1);
            theme.Accent = D2D1::ColorF(c.R / 255.0f, c.G / 255.0f, c.B / 255.0f, 1.0f);
        }
        catch (winrt::hresult_error const&)
        {
        }
        if (s_chosen && s_chosen->Accent)
        {
            auto shades = *s_chosen->Shades();
            theme.Accent = D2D1::ColorF(theme.Dark ? shades.Light2 : shades.Dark1);
            // Text on it is black in dark here, so it is the lighter one.
            if (s_chosen->Own) theme.Accent = D2D1::ColorF(*s_chosen->Accent);
        }
        return theme;
    }

    // ------------------------------------------------------------ text

    View::View(ID2D1Factory1* d2d, IDWriteFactory* dwrite)
    {
        m_d2d.copy_from(d2d);
        m_dwrite.copy_from(dwrite);

        // WinUI's own font where there is one - Segoe UI Variable, its
        // optical size following the text's - otherwise Segoe UI.
        winrt::com_ptr<IDWriteFontCollection> fonts;
        m_dwrite->GetSystemFontCollection(fonts.put());
        if (auto six = m_dwrite.try_as<IDWriteFactory6>())
        {
            winrt::com_ptr<IDWriteFontCollection2> typographic;
            if (SUCCEEDED(six->GetSystemFontCollection(FALSE, DWRITE_FONT_FAMILY_MODEL_TYPOGRAPHIC, typographic.put())) &&
                HasFamily(typographic.get(), L"Segoe UI Variable"))
                m_textFamily = L"Segoe UI Variable";
        }
        if (m_textFamily.empty()) m_textFamily = L"Segoe UI";
        m_iconFamily = HasFamily(fonts.get(), L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";

        m_body = MakeFormat(14, DWRITE_FONT_WEIGHT_NORMAL);
        m_bodyStrong = MakeFormat(14, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        m_caption = MakeFormat(12, DWRITE_FONT_WEIGHT_NORMAL);
        m_captionStrong = MakeFormat(12, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        m_icon16 = MakeFormat(16, DWRITE_FONT_WEIGHT_NORMAL, true);
    }

    winrt::com_ptr<IDWriteTextFormat> View::MakeFormat(float size, DWRITE_FONT_WEIGHT weight, bool icons) const
    {
        winrt::com_ptr<IDWriteTextFormat> format;
        if (!icons && m_textFamily == L"Segoe UI Variable")
        {
            auto six = m_dwrite.as<IDWriteFactory6>();
            DWRITE_FONT_AXIS_VALUE axes[] = { { DWRITE_FONT_AXIS_TAG_WEIGHT, static_cast<float>(weight) } };
            winrt::com_ptr<IDWriteTextFormat3> typographic;
            if (SUCCEEDED(six->CreateTextFormat(m_textFamily.c_str(), nullptr, axes, 1, size, L"", typographic.put())))
            {
                typographic->SetAutomaticFontAxes(DWRITE_AUTOMATIC_FONT_AXES_OPTICAL_SIZE);
                format = typographic;
            }
        }
        if (!format)
            m_dwrite->CreateTextFormat(icons ? m_iconFamily.c_str() : (m_textFamily == L"Segoe UI Variable" ? L"Segoe UI" : m_textFamily.c_str()),
                                       nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"",
                                       format.put());
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        return format;
    }

    winrt::com_ptr<IDWriteTextLayout> View::MakeLayout(std::wstring const& text, IDWriteTextFormat* format, float width,
                                                       int maxLines, bool trimmed) const
    {
        winrt::com_ptr<IDWriteTextLayout> layout;
        m_dwrite->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format, std::max(width, 1.0f), 100000.0f,
                                   layout.put());
        layout->SetWordWrapping(maxLines == 1 ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
        if (trimmed)
        {
            DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            winrt::com_ptr<IDWriteInlineObject> sign;
            m_dwrite->CreateEllipsisTrimmingSign(layout.get(), sign.put());
            layout->SetTrimming(&trimming, sign.get());
        }
        // At most so many lines, the last ending in an ellipsis where the
        // text goes on: the layout cut to their height, the trimming does
        // the rest.
        if (maxLines > 1)
        {
            UINT32 count = 0;
            layout->GetLineMetrics(nullptr, 0, &count);
            if (count > static_cast<UINT32>(maxLines))
            {
                std::vector<DWRITE_LINE_METRICS> lines(count);
                layout->GetLineMetrics(lines.data(), count, &count);
                float height = 0;
                for (int i = 0; i < maxLines; ++i) height += lines[i].height;
                layout->SetMaxHeight(height);
            }
        }
        return layout;
    }

    float View::HeightOf(IDWriteTextLayout* layout)
    {
        if (!layout) return 0;
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        return std::min(metrics.height, layout->GetMaxHeight());
    }

    float View::WidthOf(IDWriteTextLayout* layout)
    {
        if (!layout) return 0;
        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        return metrics.widthIncludingTrailingWhitespace;
    }

    // ------------------------------------------------------------ layout

    void View::SetContent(Content content)
    {
        m_content = std::move(content);
        if (m_hover.InRow()) m_hover = {};
        if (m_pressed.InRow()) m_pressed = {};
        if (m_focus.InRow() && m_focus.Row >= m_content.Lines.size()) m_focus = {};
    }

    bool View::SamePlaces(Content const& content) const
    {
        return std::equal(m_content.Lines.begin(), m_content.Lines.end(), content.Lines.begin(), content.Lines.end(),
                          [](auto const& a, auto const& b) { return a.Of.Id == b.Of.Id && a.Of.Asks == b.Of.Asks; });
    }

    int64_t View::KeyOf(size_t row) const
    {
        if (row >= m_content.Lines.size()) return 0;
        auto const& entry = m_content.Lines[row].Of;
        auto number = static_cast<int64_t>(_wtoi(entry.Id.c_str() + (entry.Id.empty() ? 0 : 1)));
        return number << 32 | static_cast<uint32_t>(std::hash<std::wstring>{}(entry.Asks ? entry.Asks->Item : L""));
    }

    void View::SetTheme(Theme const& theme)
    {
        m_theme = theme;
    }

    void View::LayoutRow(Row& row, Content::Line const& line, float top)
    {
        row = Row{};
        auto const& entry = line.Of;
        float left = Outer + RowPadding + DotSize + DotGap;
        float right = View::Width - Outer - RowPadding;

        row.Project = MakeLayout(entry.Project, m_caption.get(), 130, 1, true);
        row.ProjectWidth = (std::min)(130.0f, WidthOf(row.Project.get()));
        bool strong = entry.Is == Core::Ui::Entry::Kind::Waiting || entry.Is == Core::Ui::Entry::Kind::Finished;
        row.Title = MakeLayout(entry.Title, (strong ? m_bodyStrong : m_body).get(), right - left - 8 - row.ProjectWidth, 1, true);
        row.TitleHeight = HeightOf(row.Title.get());
        row.LineTop = top + RowInset + row.TitleHeight + 1;
        row.Line = MakeLayout(line.Second, m_caption.get(), right - left, 0, false);
        UINT32 lines = 0;
        row.Line->GetLineMetrics(nullptr, 0, &lines);
        bool asks = entry.Asks.has_value();
        bool whole = lines <= static_cast<UINT32>(MostLines);
        if (!asks || !whole) row.Line = MakeLayout(line.Second, m_caption.get(), right - left, asks ? MostLines : 1, true);
        row.Answers = asks && entry.Asks->Whole && entry.Asks->CanDeny && whole;

        float bottom = row.LineTop + HeightOf(row.Line.get());
        if (asks)
        {
            float x = left, y = bottom + 7;
            auto button = [&](wchar_t const* text)
            {
                auto width = std::ceil(WidthOf(MakeLayout(Strings::Get(text), m_captionStrong.get(), 1000, 1, false).get())) + 2 * AnswerPadding;
                D2D1_RECT_F rect{ x, y, x + width, y + AnswerHeight };
                x += width + AnswerGap;
                return rect;
            };
            row.First = button(row.Answers ? L"PageAllow" : L"PanelShow");
            if (entry.Asks->CanDeny) row.Second = button(L"PageDeny");
            bottom = y + AnswerHeight + 2;
        }
        row.Rect = { Outer, top, View::Width - Outer, bottom + RowInset };
    }

    float View::Layout(float maxHeight)
    {
        float textWidth = View::Width - 2 * Outer - 2 * RowPadding;
        m_title = MakeLayout(TitleText(), m_bodyStrong.get(), textWidth - 2 * ButtonSize - 8, 1, true);
        float titleHeight = HeightOf(m_title.get());
        m_titleRect = { Outer + RowPadding, Top + (ButtonSize - titleHeight) / 2, Outer + RowPadding + textWidth, Top + (ButtonSize + titleHeight) / 2 };
        m_rowsTop = Top + ButtonSize + 4;

        m_rows.resize(m_content.Lines.size());
        float y = m_rowsTop;
        for (size_t i = 0; i < m_rows.size(); ++i)
        {
            LayoutRow(m_rows[i], m_content.Lines[i], y);
            m_rows[i].Divider = i + 1 < m_rows.size();
            y = m_rows[i].Rect.bottom;
        }
        m_rowsHeight = y - m_rowsTop;

        float statusBlock = 0;
        m_status = nullptr;
        m_statusRect = {};
        if (m_rows.empty())
        {
            m_status = MakeLayout(StatusText(), m_caption.get(), textWidth, 0, false);
            float h = HeightOf(m_status.get());
            m_statusRect = { Outer + RowPadding, m_rowsTop + 6, Outer + RowPadding + textWidth, m_rowsTop + 6 + h };
            statusBlock = 6 + h + 10;
        }

        // Taller than there is room for: the rows scroll, the panel as tall
        // as the room.
        float full = m_rowsTop + m_rowsHeight + statusBlock + Bottom;
        m_viewport = m_rowsHeight;
        if (full > maxHeight && maxHeight > 0) m_viewport = std::max(0.0f, m_rowsHeight - (full - maxHeight));
        m_scroll = std::clamp(m_scroll, 0.0f, m_rowsHeight - m_viewport);
        m_height = m_rowsTop + m_viewport + statusBlock + Bottom;
        m_openGlyph = MakeLayout(L"\xE8A7", m_icon16.get(), ButtonSize, 1, false);
        return m_height;
    }

    // ------------------------------------------------------------ what is where

    D2D1_RECT_F View::Bounds(Target const& target) const
    {
        float right = View::Width - Outer - 6;
        if (target.What == Target::Kind::Open) return { right - ButtonSize, Top, right, Top + ButtonSize };
        if (target.What == Target::Kind::Settings) return { right - 2 * ButtonSize, Top, right - ButtonSize, Top + ButtonSize };
        if (!target.InRow() || target.Row >= m_rows.size()) return {};
        auto const& row = m_rows[target.Row];
        return Offset(target.What == Target::Kind::Row ? row.Rect : target.What == Target::Kind::Deny ? row.Second : row.First, -m_scroll);
    }

    bool View::PointerInRows(D2D1_POINT_2F point) const
    {
        return point.y >= m_rowsTop && point.y < m_rowsTop + m_viewport && point.x >= 0 && point.x < View::Width;
    }

    bool View::IsInView(Target const& target) const
    {
        if (!target.InRow()) return target.What != Target::Kind::None;
        auto r = Bounds(target);
        return r.bottom > m_rowsTop && r.top < m_rowsTop + m_viewport;
    }

    Target View::HitTest(D2D1_POINT_2F point) const
    {
        auto all = Focusables();
        // What is in a row is after it.
        for (auto each = all.rbegin(); each != all.rend(); ++each)
            if ((!each->InRow() || PointerInRows(point)) && Contains(Bounds(*each), point)) return *each;
        return {};
    }

    std::vector<Target> View::Focusables() const
    {
        std::vector<Target> all;
        for (size_t i = 0; i < m_rows.size(); ++i)
        {
            all.push_back({ Target::Kind::Row, i });
            if (m_rows[i].First.right > 0) all.push_back({ m_rows[i].Answers ? Target::Kind::Allow : Target::Kind::Show, i });
            if (m_rows[i].Second.right > 0) all.push_back({ Target::Kind::Deny, i });
        }
        all.push_back({ Target::Kind::Settings, 0 });
        all.push_back({ Target::Kind::Open, 0 });
        return all;
    }

    bool View::ScrollBy(float dy)
    {
        float before = m_scroll;
        m_scroll = std::clamp(m_scroll + dy, 0.0f, std::max(0.0f, m_rowsHeight - m_viewport));
        return m_scroll != before;
    }

    void View::ScrollIntoView(Target const& target)
    {
        if (!target.InRow() || target.Row >= m_rows.size()) return;
        auto const& r = m_rows[target.Row].Rect;
        float top = r.top - m_rowsTop, bottom = r.bottom - m_rowsTop;
        if (top < m_scroll) m_scroll = top;
        else if (bottom > m_scroll + m_viewport) m_scroll = bottom - m_viewport;
        m_scroll = std::clamp(m_scroll, 0.0f, std::max(0.0f, m_rowsHeight - m_viewport));
    }

    std::wstring View::TitleText() const { return Strings::Get(L"PanelTitle"); }

    std::wstring View::StatusText() const { return m_content.Lines.empty() ? Strings::Get(L"PanelNothing") : std::wstring(); }

    std::wstring View::NameOf(Target const& target) const
    {
        if (target.What == Target::Kind::Open) return Strings::Get(L"TrayOpen");
        if (target.What == Target::Kind::Settings) return Strings::Get(L"TraySettings");
        if (!target.InRow() || target.Row >= m_content.Lines.size()) return {};
        auto const& line = m_content.Lines[target.Row];
        if (target.What == Target::Kind::Row) return line.Of.Title + L", " + line.Of.Project + L", " + line.Second;
        return Strings::Get(target.What == Target::Kind::Allow ? L"PageAllow" : target.What == Target::Kind::Deny ? L"PageDeny" : L"PanelShow") + L", " + line.Of.Title;
    }

    ID2D1Geometry* View::Gear(ID2D1DeviceContext* dc)
    {
        if (m_gear) return m_gear.get();
        winrt::com_ptr<ID2D1DeviceContext5> five;
        if (FAILED(dc->QueryInterface(IID_PPV_ARGS(five.put())))) return nullptr;
        std::string svg = winrt::to_string(GearSvg);
        auto stream = StreamOf(svg.data(), svg.size());
        winrt::com_ptr<ID2D1SvgDocument> document;
        if (!stream || FAILED(five->CreateSvgDocument(stream.get(), { 20, 20 }, document.put()))) return nullptr;
        winrt::com_ptr<ID2D1SvgElement> root, path;
        document->GetRoot(root.put());
        if (!root) return nullptr;
        root->GetFirstChild(path.put());
        if (!path) return nullptr;
        winrt::com_ptr<ID2D1SvgPathData> data;
        if (FAILED(path->GetAttributeValue(L"d", IID_PPV_ARGS(data.put()))) || !data) return nullptr;
        winrt::com_ptr<ID2D1PathGeometry1> geometry;
        if (FAILED(data->CreatePathGeometry(D2D1_FILL_MODE_WINDING, geometry.put()))) return nullptr;
        m_gear = geometry;
        return m_gear.get();
    }

    void View::DeviceLost()
    {
        m_device = nullptr;
        m_gear = nullptr;
    }

    // ------------------------------------------------------------ drawing

    void View::DrawButton(ID2D1DeviceContext* dc, D2D1_RECT_F rect, std::wstring const& text, bool main, bool hovered, bool pressed)
    {
        // As WinUI's accent button and its plain one.
        auto p = PaletteOf(m_theme);
        winrt::com_ptr<ID2D1SolidColorBrush> fill, ink, edge;
        auto back = main ? Faded(p.Accent, pressed ? 0.8f : hovered ? 0.9f : 1.0f)
                         : p.HoverInverts && hovered ? p.RowHover : m_theme.Dark ? Argb(pressed ? 0x08FFFFFF : hovered ? 0x15FFFFFF : 0x0FFFFFFF)
                                                                                 : Argb(pressed ? 0x4DF9F9F9 : hovered ? 0x80F9F9F9 : 0xB3FFFFFF);
        dc->CreateSolidColorBrush(back, fill.put());
        dc->CreateSolidColorBrush(main ? p.OnAccent : p.HoverInverts && hovered ? p.HoverText : p.Primary, ink.put());
        dc->CreateSolidColorBrush(p.HoverInverts ? p.Primary : m_theme.Dark ? Argb(0x18FFFFFF) : Argb(0x29000000), edge.put());
        dc->FillRoundedRectangle({ rect, Radius, Radius }, fill.get());
        if (!main) dc->DrawRoundedRectangle({ { rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f }, Radius, Radius }, edge.get(), 1);
        auto words = MakeLayout(text, m_captionStrong.get(), rect.right - rect.left, 1, false);
        words->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        dc->DrawTextLayout({ rect.left, rect.top + (AnswerHeight - HeightOf(words.get())) / 2 }, words.get(), ink.get());
    }

    void View::DrawFocus(ID2D1DeviceContext* dc, D2D1_RECT_F rect, float radius, float scale)
    {
        // WinUI's: two pixels of the outer colour round one of the inner,
        // three outside the control.
        winrt::com_ptr<ID2D1SolidColorBrush> outer, inner;
        auto p = PaletteOf(m_theme);
        dc->CreateSolidColorBrush(p.FocusOuter, outer.put());
        dc->CreateSolidColorBrush(p.FocusInner, inner.put());
        float px = 1.0f / scale;
        D2D1_RECT_F o{ rect.left - 3 + px, rect.top - 3 + px, rect.right + 3 - px, rect.bottom + 3 - px };
        dc->DrawRoundedRectangle({ o, radius + 3, radius + 3 }, outer.get(), 2 * px);
        D2D1_RECT_F i{ rect.left - 1 + px / 2, rect.top - 1 + px / 2, rect.right + 1 - px / 2, rect.bottom + 1 - px / 2 };
        dc->DrawRoundedRectangle({ i, radius + 1, radius + 1 }, inner.get(), px);
    }

    void View::Draw(ID2D1DeviceContext* dc, float scale, bool opaque)
    {
        if (m_device != dc)
        {
            DeviceLost();
            m_device = dc;
        }
        auto p = PaletteOf(m_theme);
        dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        dc->Clear(opaque ? p.Backdrop : D2D1::ColorF(0, 0, 0, 0));

        auto brush = [&](D2D1_COLOR_F c)
        {
            winrt::com_ptr<ID2D1SolidColorBrush> b;
            dc->CreateSolidColorBrush(c, b.put());
            return b;
        };
        auto surface = brush(p.Surface), divider = brush(p.Divider), primary = brush(p.Primary), secondary = brush(p.Secondary), strong = brush(p.Strong);
        float px = 1.0f / scale;
        auto snap = [scale](float v) { return std::round(v * scale) / scale; };
        constexpr auto Colours = D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT;

        dc->FillRectangle({ 0, 0, View::Width, m_height }, surface.get());
        if (m_title) dc->DrawTextLayout({ m_titleRect.left, m_titleRect.top }, m_title.get(), primary.get(), Colours);

        // The rows, cut off where they scroll.
        dc->PushAxisAlignedClip({ 0, m_rowsTop, View::Width, m_rowsTop + m_viewport }, D2D1_ANTIALIAS_MODE_ALIASED);
        for (size_t i = 0; i < m_rows.size(); ++i)
        {
            auto const& row = m_rows[i];
            auto const& entry = m_content.Lines[i].Of;
            Target target{ Target::Kind::Row, i };
            auto rect = Bounds(target);
            if (rect.bottom < m_rowsTop || rect.top > m_rowsTop + m_viewport) continue;
            float dy = -m_scroll;

            bool hovered = m_hover == target, pressed = hovered && m_pressed == target;
            if (hovered) dc->FillRoundedRectangle({ rect, Radius, Radius }, brush(pressed ? p.RowPressed : p.RowHover).get());
            bool inverted = p.HoverInverts && hovered;
            auto text = [&](winrt::com_ptr<ID2D1SolidColorBrush> const& b) { return inverted ? brush(p.HoverText) : b; };

            float left = Outer + RowPadding, right = View::Width - Outer - RowPadding;
            float y = row.Rect.top + dy + RowInset;
            // The same dots as on the window's left side.
            using Kind = Core::Ui::Entry::Kind;
            auto dot = text(brush(entry.Is == Kind::Waiting ? p.Orange : entry.Is == Kind::Finished ? (entry.Failed ? p.Red : p.Accent) : p.Green));
            D2D1_ELLIPSE round{ { left + DotSize / 2, y + row.TitleHeight / 2 }, DotSize / 2, DotSize / 2 };
            if (entry.Is == Kind::Background)
            {
                round.radiusX = round.radiusY = DotSize / 2 - 0.75f;
                dc->DrawEllipse(round, dot.get(), 1.5f);
            }
            else dc->FillEllipse(round, dot.get());

            float at = left + DotSize + DotGap;
            dc->DrawTextLayout({ at, y }, row.Title.get(), text(primary).get(), Colours);
            dc->DrawTextLayout({ right - row.ProjectWidth, y + (row.TitleHeight - HeightOf(row.Project.get())) / 2 }, row.Project.get(), text(secondary).get(), Colours);
            dc->DrawTextLayout({ at, row.LineTop + dy }, row.Line.get(), text(entry.Asks ? primary : secondary).get(), Colours);

            auto button = [&](Target::Kind kind, wchar_t const* words, bool main)
            {
                Target one{ kind, i };
                DrawButton(dc, Bounds(one), Strings::Get(words), main, m_hover == one, m_hover == one && m_pressed == one);
            };
            if (row.Answers) button(Target::Kind::Allow, L"PageAllow", true);
            else if (row.First.right > 0) button(Target::Kind::Show, L"PanelShow", true);
            if (row.Second.right > 0) button(Target::Kind::Deny, L"PageDeny", false);

            if (row.Divider)
            {
                float bottom = snap(rect.bottom);
                dc->FillRectangle({ left, bottom - px, right, bottom }, divider.get());
            }
        }

        // The rows' scroll bar, thin, while the pointer is over them.
        if (m_viewport < m_rowsHeight && m_pointerInRows && m_rowsHeight > 0)
        {
            float track = m_viewport - 8;
            float thumb = std::max(24.0f, track * m_viewport / m_rowsHeight);
            float at = m_rowsTop + 4 + (track - thumb) * (m_scroll / (m_rowsHeight - m_viewport));
            dc->FillRoundedRectangle({ { View::Width - Outer - 4, at, View::Width - Outer - 2, at + thumb }, 1, 1 }, strong.get());
        }
        dc->PopAxisAlignedClip();

        if (m_status) dc->DrawTextLayout({ m_statusRect.left, m_statusRect.top }, m_status.get(), secondary.get(), Colours);

        // The two at the top.
        for (auto kind : { Target::Kind::Settings, Target::Kind::Open })
        {
            Target target{ kind, 0 };
            auto rect = Bounds(target);
            bool hovered = m_hover == target, pressed = hovered && m_pressed == target;
            if (hovered) dc->FillRoundedRectangle({ rect, Radius, Radius }, brush(pressed ? p.SubtlePressed : p.SubtleHover).get());
            auto ink = (p.HoverInverts && hovered) ? brush(p.HoverText) : primary;
            if (kind == Target::Kind::Open && m_openGlyph)
            {
                m_openGlyph->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                dc->DrawTextLayout({ rect.left, rect.top + (ButtonSize - HeightOf(m_openGlyph.get())) / 2 }, m_openGlyph.get(), ink.get());
            }
            else if (auto gear = kind == Target::Kind::Settings ? Gear(dc) : nullptr)
            {
                // The 20-unit icon in a 16 DIP box, in the button's middle.
                D2D1_MATRIX_3X2_F before;
                dc->GetTransform(&before);
                float s = 16.0f / 20.0f;
                dc->SetTransform(D2D1::Matrix3x2F::Scale(s, s) *
                                 D2D1::Matrix3x2F::Translation(rect.left + (ButtonSize - 16) / 2, rect.top + (ButtonSize - 16) / 2) * before);
                dc->FillGeometry(gear, ink.get());
                dc->SetTransform(before);
            }
        }

        if (m_focusVisible && m_focus)
        {
            auto rect = Bounds(m_focus);
            bool row = m_focus.InRow();
            if (row) dc->PushAxisAlignedClip({ 0, m_rowsTop - 3, View::Width, m_rowsTop + m_viewport + 3 }, D2D1_ANTIALIAS_MODE_ALIASED);
            DrawFocus(dc, rect, Radius, scale);
            if (row) dc->PopAxisAlignedClip();
        }
    }
}
