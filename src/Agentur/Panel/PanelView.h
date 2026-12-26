#pragma once

#include "WindowsTheme.h"

#include <d2d1_3.h>
#include <dwrite_3.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Ui/Taskbar.h"

/// The taskbar panel's content (DESIGN.md section 9), drawn with Direct2D in
/// the host process, so that the panel opens without starting WinUI: the
/// conversations that something goes on in, in Fluent's colours. After
/// Kabelpost's.
///
/// The view lays out and draws; PanelWindow puts it on the screen and turns
/// the user's input into what the view should show. Sizes are in DIPs.
namespace Agentur::Panel
{
    /// What the panel shows: Core::Ui::Entry, sorted, with its second line.
    struct Content
    {
        struct Line
        {
            Core::Ui::Entry Of;
            std::wstring Second;
        };
        std::vector<Line> Lines;
        bool operator==(Content const& other) const;
    };

    /// How to colour it: the app's theme, high contrast, and whether the
    /// acrylic behind it shows through (transparency effects on).
    struct Theme
    {
        bool Dark{ false };
        bool HighContrast{ false };
        bool Translucent{ true };
        D2D1_COLOR_F Accent{ 0.0f, 0.37f, 0.72f, 1.0f };
    };

    /// One of Windows' themes, chosen for Agentur; nothing is the one Windows has.
    void Choose(std::optional<Core::WindowsTheme> theme);

    /// The theme chosen, or that Windows has now (or --theme's).
    Theme CurrentTheme();

    /// Something in the panel the user can point at or move to.
    struct Target
    {
        /// Row: the whole of it, which opens the conversation. Allow, Deny
        /// and Show are buttons in it.
        enum class Kind { None, Row, Allow, Deny, Show, Settings, Open } What{ Kind::None };
        size_t Row{ 0 };

        bool InRow() const { return What >= Kind::Row && What <= Kind::Show; }
        bool operator==(Target const& other) const { return What == other.What && (!InRow() || Row == other.Row); }
        bool operator!=(Target const& other) const { return !(*this == other); }
        explicit operator bool() const { return What != Kind::None; }
    };

    class View
    {
    public:
        static constexpr float Width = 360;

        View(ID2D1Factory1* d2d, IDWriteFactory* dwrite);

        void SetContent(Content content);
        Content const& Shown() const { return m_content; }
        /// Whether nothing would move or come and go with it.
        bool SamePlaces(Content const& content) const;
        void SetTheme(Theme const& theme);
        Theme const& CurrentThemeOf() const { return m_theme; }

        /// Lays the panel out, its rows scrolled when it would be taller than
        /// maxHeight. Returns its height.
        float Layout(float maxHeight);
        float Height() const { return m_height; }

        /// Draws it all, at scale screen pixels to the DIP (for lines a
        /// pixel wide). opaque: under nothing, as the probe's picture is -
        /// the acrylic's place taken by a colour of its own.
        void Draw(ID2D1DeviceContext* dc, float scale, bool opaque = false);

        /// Releases what was made for a device that is gone.
        void DeviceLost();

        Target HitTest(D2D1_POINT_2F point) const;
        D2D1_RECT_F Bounds(Target const& target) const;

        void SetHover(Target const& target) { m_hover = target; }
        void SetPressed(Target const& target) { m_pressed = target; }
        /// The keyboard's place, with its focus rectangle when visible - not
        /// after a click, as in Windows.
        void SetFocus(Target const& target, bool visible)
        {
            m_focus = target;
            m_focusVisible = visible;
        }
        Target Focus() const { return m_focus; }
        bool FocusVisible() const { return m_focusVisible; }
        bool PointerInRows(D2D1_POINT_2F point) const;
        /// Whether any of it is where the rows can be seen, not scrolled away.
        bool IsInView(Target const& target) const;
        void SetPointerInRows(bool inRows) { m_pointerInRows = inRows; }

        /// Everything that takes the keyboard, in Tab order.
        std::vector<Target> Focusables() const;

        /// Scrolls the rows; false when they cannot move that way.
        bool ScrollBy(float dy);
        void ScrollToTop() { m_scroll = 0; }
        void ScrollIntoView(Target const& target);

        size_t RowCount() const { return m_rows.size(); }
        Core::Ui::Entry EntryAt(size_t row) const { return row < m_content.Lines.size() ? m_content.Lines[row].Of : Core::Ui::Entry{}; }
        /// The conversation and what it asks, as a number.
        int64_t KeyOf(size_t row) const;

        /// What a screen reader says, and what a tooltip shows.
        std::wstring NameOf(Target const& target) const;
        std::wstring TitleText() const;
        /// That there is nothing, or empty when there are rows.
        std::wstring StatusText() const;
    private:
        struct Row
        {
            D2D1_RECT_F Rect{}; // the row's whole target, in content space
            D2D1_RECT_F First{}, Second{}; // its buttons; empty for none
            /// Asks for a yes or no, and all of what it asks can be read.
            bool Answers{ false };
            winrt::com_ptr<IDWriteTextLayout> Title, Project, Line;
            float LineTop{ 0 }, TitleHeight{ 0 }, ProjectWidth{ 0 };
            bool Divider{ false };
        };

        winrt::com_ptr<IDWriteTextFormat> MakeFormat(float size, DWRITE_FONT_WEIGHT weight, bool icons = false) const;
        winrt::com_ptr<IDWriteTextLayout> MakeLayout(std::wstring const& text, IDWriteTextFormat* format, float width,
                                                     int maxLines, bool trimmed) const;
        static float HeightOf(IDWriteTextLayout* layout);
        static float WidthOf(IDWriteTextLayout* layout);
        void LayoutRow(Row& row, Content::Line const& line, float top);
        void DrawButton(ID2D1DeviceContext* dc, D2D1_RECT_F rect, std::wstring const& text, bool main, bool hovered, bool pressed);

        void DrawFocus(ID2D1DeviceContext* dc, D2D1_RECT_F rect, float radius, float scale);
        ID2D1Geometry* Gear(ID2D1DeviceContext* dc);

        winrt::com_ptr<ID2D1Factory1> m_d2d;
        winrt::com_ptr<IDWriteFactory> m_dwrite;
        std::wstring m_textFamily;
        std::wstring m_iconFamily;
        winrt::com_ptr<IDWriteTextFormat> m_body, m_bodyStrong, m_caption, m_captionStrong, m_icon16;

        Content m_content;
        Theme m_theme;

        std::vector<Row> m_rows;
        float m_height{ 0 };
        float m_rowsTop{ 0 };
        float m_rowsHeight{ 0 };   // the rows' own height
        float m_viewport{ 0 };     // how much of it is in view
        float m_scroll{ 0 };
        D2D1_RECT_F m_titleRect{}, m_statusRect{};
        winrt::com_ptr<IDWriteTextLayout> m_title, m_status, m_openGlyph;

        Target m_hover, m_pressed, m_focus;
        bool m_focusVisible{ false };
        bool m_pointerInRows{ false };

        // Made for one device context, and made again for another.
        ID2D1DeviceContext* m_device{ nullptr };
        winrt::com_ptr<ID2D1Geometry> m_gear;
    };
}
