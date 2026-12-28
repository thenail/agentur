#include "pch.h"
#include "MainWindow.xaml.h"
#include "Chat/Words.h"
#include "Strings.h"

// The last minute on the resource use page: the whole PC at the top, and the
// small lines beside the figures (DESIGN.md section 8, "Resource use").

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Strings = ::Agentur::Strings;
namespace Usage = ::Agentur::Core::Usage;

namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr double PlotHeight = 140, Gap = 12;
        /// Narrower than this, the rows have no lines.
        constexpr double Wide = 760;
        /// From this on the three graphs stand beside each other with the disk
        /// below; otherwise the cards stand two and two.
        constexpr double Three = 860;
        /// The same for four, with the temperature.
        constexpr double Four = 980;
        /// The cards, in m_pcCards and m_pcTrails.
        enum : int { Cpu, Memory, Disk, Gpu, Heat, Cards };
        /// At the sides of the page, and the widest that it is.
        constexpr double Sides = 72, Most = 1200;
        constexpr int Colours = 8;

        Style Look(wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Style>(); }
        std::wstring Degrees(double value) { return std::to_wstring(std::lround(value)) + L" \x00B0" L"C"; }
        double Clock() { return static_cast<double>(GetTickCount64()) / 1000; }
        std::wstring Say(wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }
        ColumnDefinition Share(double part)
        {
            ColumnDefinition column;
            column.Width(GridLength{ part, GridUnitType::Star });
            return column;
        }
        Shapes::Path MakeLine()
        {
            Shapes::Path line;
            line.StrokeThickness(1.5);
            line.StrokeLineJoin(Media::PenLineJoin::Round);
            return line;
        }
        /// Only a new one: it is asked for at each drawing.
        void Dress(Shapes::Shape const& shape, int colour)
        {
            auto style = Look((L"Trail" + std::to_wstring(colour)).c_str());
            if (shape.Style() != style) shape.Style(style);
        }

        struct Drawing
        {
            Media::PathGeometry Line, Fill;
        };
        Drawing Plot(Usage::Trail const& trail, double now, double width, double height, double top)
        {
            Drawing drawn;
            if (width <= 0) return drawn;
            // Half of the line would be outside at the edges.
            height -= 3;
            for (auto const& points : trail.Lines(now, width, height, top))
            {
                auto at = [](std::pair<double, double> const& point) { return Windows::Foundation::Point{ static_cast<float>(point.first), static_cast<float>(point.second + 1) }; };
                Media::PolyLineSegment along, below;
                for (auto const& point : points)
                {
                    along.Points().Append(at(point));
                    below.Points().Append(at(point));
                }
                below.Points().Append(at({ points.back().first, height + 1 }));
                Media::PathFigure stroke, area;
                stroke.StartPoint(at(points.front()));
                stroke.Segments().Append(along);
                stroke.IsFilled(false);
                drawn.Line.Figures().Append(stroke);
                area.StartPoint(at({ points.front().first, height + 1 }));
                area.Segments().Append(below);
                area.IsClosed(true);
                drawn.Fill.Figures().Append(area);
            }
            return drawn;
        }
    }

    MainWindow::TrailView MainWindow::MakeTrail(double height)
    {
        TrailView view;
        view.Whole = Grid();
        view.Whole.Height(height);
        view.Whole.Style(Look(L"TrailPlot"));
        view.Fill = Shapes::Path();
        view.Fill.StrokeThickness(0);
        view.Fill.Opacity(0.14);
        view.Line = MakeLine();
        view.Whole.Children().Append(view.Fill);
        view.Whole.Children().Append(view.Line);
        return view;
    }

    void MainWindow::DrawTrail(TrailView const& view, Usage::Trail const& trail, double now, double width, double top, int colour)
    {
        auto drawn = Plot(trail, now, width, view.Whole.Height(), top);
        Dress(view.Line, colour);
        Dress(view.Fill, colour);
        view.Line.Data(drawn.Line);
        view.Fill.Data(drawn.Fill);
    }

    /// What the host has told is kept for a minute, for each row.
    void MainWindow::KeepTrails()
    {
        auto now = m_sharesAt = Clock();
        for (auto const& [name, use] : m_services->Usage.Each())
        {
            auto& trails = m_trails[name];
            trails[0].Add(now, use.Cpu);
            trails[1].Add(now, use.Memory);
            trails[2].Add(now, use.Gpu);
        }
        std::erase_if(m_trails, [&](auto const& each) { return each.second[0].Over(now) && each.second[1].Over(now); });

        for (auto const& [name, trails] : m_trails)
        {
            if (!name.starts_with(L"project:") || m_colours.contains(name)) continue;
            auto free = [&]
            {
                for (int colour = 1; colour <= Colours; ++colour)
                    if (std::none_of(m_colours.begin(), m_colours.end(), [&](auto const& each) { return each.second == colour; })) return colour;
                return 0;
            };
            // One that is not on show gives its colour away only when it must.
            if (!free()) std::erase_if(m_colours, [&](auto const& each) { return !m_trails.contains(each.first); });
            if (auto colour = free()) m_colours[name] = colour;
        }
    }

    void MainWindow::KeepPc(::Agentur::Native::PcMeter::Reading const& now)
    {
        m_pcNow = now;
        m_pcAt = Clock();
        m_pcTrails[Cpu].Add(m_pcAt, now.Cpu);
        m_pcTrails[Memory].Add(m_pcAt, now.Memory);
        m_pcTrails[Gpu].Add(m_pcAt, now.Gpu);
        m_pcTrails[Heat].Add(m_pcAt, now.Heat ? now.Heat->Hottest : -1);
        if (now.Heat) m_heatTop = now.Heat->Most;
        if (m_page == Shown::Use) DrawPc();
    }

    void MainWindow::DrawPc()
    {
        for (int i = 0; i < Cards && !m_pcCards[i].Whole; ++i)
        {
            auto& card = m_pcCards[i];
            card.Whole = Border();
            card.Whole.Style(Look(L"PcCard"));
            StackPanel inside;
            Grid head;
            head.ColumnDefinitions().Append(Share(1));
            ColumnDefinition number;
            number.Width(GridLength{ 0, GridUnitType::Auto });
            head.ColumnDefinitions().Append(number);
            TextBlock name;
            name.Text(i == Cpu ? L"CPU" : i == Memory ? hstring(Strings::Get(L"UseMemoryHeader/Text")) : i == Disk ? hstring(Strings::Get(L"MeterDisk")) : i == Gpu ? L"GPU" : hstring(Strings::Get(L"MeterHeat")));
            name.Style(Look(L"SecondaryText"));
            name.VerticalAlignment(VerticalAlignment::Center);
            card.Number = TextBlock();
            card.Number.Style(Look(L"PcNumber"));
            Grid::SetColumn(card.Number, 1);
            head.Children().Append(name);
            head.Children().Append(card.Number);
            inside.Children().Append(head);
            if (i == Disk)
            {
                // How full it is does not change within a minute.
                Grid bar;
                bar.Height(24);
                Border track, fill;
                track.Style(Look(L"PlanTrack"));
                fill.Style(Look(L"PlanFill"));
                fill.HorizontalAlignment(HorizontalAlignment::Stretch);
                track.VerticalAlignment(VerticalAlignment::Center);
                fill.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumnSpan(track, 2);
                bar.ColumnDefinitions().Append(Share(0));
                bar.ColumnDefinitions().Append(Share(1));
                bar.Children().Append(track);
                bar.Children().Append(fill);
                card.Bar = bar;
                inside.Children().Append(bar);
            }
            else
            {
                card.Plot = MakeTrail(PlotHeight);
                card.Plot.Whole.Margin(Thickness{ 0, 8, 0, 0 });
                // What is beside the pointer may stand over the caption.
                Canvas::SetZIndex(card.Plot.Whole, 1);
                card.Cross = Shapes::Rectangle();
                card.Cross.Style(Look(L"TrailCross"));
                card.Cross.Visibility(Visibility::Collapsed);
                card.Plot.Whole.Children().Append(card.Cross);
                card.Over = Canvas();
                card.Over.IsHitTestVisible(false);
                card.Readout = Border();
                card.Readout.Style(Look(L"TrailReadout"));
                card.Readout.Visibility(Visibility::Collapsed);
                card.Over.Children().Append(card.Readout);
                card.Plot.Whole.Children().Append(card.Over);
                card.Plot.Whole.SizeChanged([this](auto&&, auto&&) { if (m_page == Shown::Use) DrawPc(); });
                card.Plot.Whole.PointerMoved([this, i](auto&&, Input::PointerRoutedEventArgs const& e)
                {
                    auto& card = m_pcCards[i];
                    auto width = card.Plot.Whole.ActualWidth();
                    card.Ago = width > 0 ? Usage::Trail::Length * (1 - std::clamp(e.GetCurrentPoint(card.Plot.Whole).Position().X / width, 0.0, 1.0)) : -1;
                    DrawPc();
                });
                auto away = [this, i](auto&&, auto&&)
                {
                    m_pcCards[i].Ago = -1;
                    DrawPc();
                };
                card.Plot.Whole.PointerExited(away);
                card.Plot.Whole.PointerCanceled(away);
                inside.Children().Append(card.Plot.Whole);
            }
            card.Caption = TextBlock();
            card.Caption.Style(Look(L"SecondaryCaption"));
            card.Caption.Margin(Thickness{ 0, 6, 0, 0 });
            card.Caption.TextTrimming(TextTrimming::CharacterEllipsis);
            if (i == Heat)
            {
                card.Caption.TextWrapping(TextWrapping::Wrap);
                // What the temperature takes, when it is not there.
                Grid below;
                below.ColumnSpacing(12);
                below.ColumnDefinitions().Append(Share(1));
                below.ColumnDefinitions().Append(ColumnDefinition());
                below.ColumnDefinitions().GetAt(1).Width(GridLength{ 0, GridUnitType::Auto });
                m_heatStart = HyperlinkButton();
                m_heatStart.Content(box_value(Strings::Get(L"HeatStart")));
                m_heatStart.Padding(Thickness{ 0, 0, 0, 0 });
                m_heatStart.Margin(Thickness{ 0, 6, 0, 0 });
                m_heatStart.FontSize(12);
                m_heatStart.Visibility(Visibility::Collapsed);
                ToolTipService::SetToolTip(m_heatStart, box_value(Strings::Get(L"HeatNeeds")));
                m_heatStart.Click([this](auto&&, auto&&) { StartHeatAsync(); });
                Grid::SetColumn(m_heatStart, 1);
                below.Children().Append(card.Caption);
                below.Children().Append(m_heatStart);
                inside.Children().Append(below);
            }
            else inside.Children().Append(card.Caption);
            card.Whole.Child(inside);
            UseCards().Children().Append(card.Whole);
        }
        PlaceUse();

        m_heatStart.Visibility(m_pcNow.HeatProgram.empty() ? Visibility::Collapsed : Visibility::Visible);
        auto minute = Strings::Get(L"UseMinute");
        for (int i = 0; i < Cards; ++i)
        {
            if (i == Heat && !m_useHeat) continue;
            auto& card = m_pcCards[i];
            auto const& now = m_pcNow;
            double value = i == Cpu ? now.Cpu : i == Memory ? now.Memory : i == Disk ? (now.Drives.empty() ? -1 : now.Drives.front().Percent) : now.Gpu;
            card.Number.Text(i != Heat ? Usage::Percent(value) : now.Heat ? Degrees(now.Heat->Hottest) : L"\x2013");
            std::wstring caption = minute;
            // Not installed, or it does not tell. Otherwise there is a button that starts it.
            if (i == Heat && !now.Heat && now.HeatProgram.empty()) caption = Strings::Get(L"HeatNeeds");
            if (i == Memory && now.Memory > 0) caption = Say(L"UseOf", { Usage::Bytes(now.MemoryUsed), Usage::Bytes(now.MemoryUsed * 100 / now.Memory) });
            if (i == Disk)
            {
                caption.clear();
                std::wstring all;
                for (auto const& drive : now.Drives)
                {
                    auto free = Say(L"DiskFree", { Usage::Bytes(drive.Size - drive.Used), Usage::Bytes(drive.Size) });
                    if (caption.empty()) caption = free;
                    all += (all.empty() ? L"" : L"\n") + drive.Name + L" " + free;
                }
                auto part = std::clamp(value, 0.0, 100.0);
                card.Bar.ColumnDefinitions().GetAt(0).Width(GridLength{ part, GridUnitType::Star });
                card.Bar.ColumnDefinitions().GetAt(1).Width(GridLength{ 100 - part, GridUnitType::Star });
                if (now.Drives.size() > 1 && card.Told != all) ToolTipService::SetToolTip(card.Whole, box_value(card.Told = all));
            }
            else
            {
                auto width = card.Plot.Whole.ActualWidth();
                // The projects are measured by themselves, a moment before or after.
                auto at = (std::max)(m_pcAt, m_sharesAt);
                DrawTrail(card.Plot, m_pcTrails[i], at, width, i == Heat ? m_heatTop : 100, 0);
                size_t which = i == Cpu ? 0 : i == Memory ? 1 : 2;
                double top = i != Memory ? 100 : now.Memory > 0 ? now.MemoryUsed * 100 / now.Memory : 0;
                for (auto const& [name, trails] : m_trails)
                {
                    // Nobody can tell which project the heat is from.
                    if (i == Heat || !name.starts_with(L"project:")) continue;
                    auto known = card.Lines.find(name);
                    if (known == card.Lines.end())
                    {
                        known = card.Lines.emplace(name, MakeLine()).first;
                        known->second.StrokeThickness(2);
                        // Over the whole PC, and under the pointer's line.
                        card.Plot.Whole.Children().InsertAt(2, known->second);
                    }
                    auto const& line = known->second;
                    Dress(line, ColourOf(name));
                    line.Data(Plot(trails[which], at, width, PlotHeight, top).Line);
                }
                std::erase_if(card.Lines, [&](auto const& each)
                {
                    if (m_trails.contains(each.first)) return false;
                    uint32_t index = 0;
                    if (card.Plot.Whole.Children().IndexOf(each.second, index)) card.Plot.Whole.Children().RemoveAt(index);
                    return true;
                });
                auto there = card.Ago >= 0 ? m_pcTrails[i].Near(at, card.Ago) : std::nullopt;
                card.Cross.Visibility(there ? Visibility::Visible : Visibility::Collapsed);
                if (there)
                {
                    card.Cross.Margin(Thickness{ (std::max)(width * (1 - there->first / Usage::Trail::Length) - 1, 0.0), 0, 0, 0 });
                    caption = Say(L"UseAgo", { std::to_wstring(std::lround(there->first)), i == Heat ? Degrees(there->second) : Usage::Percent(there->second) });
                    if (i != Heat) DrawReadout(i, there->first, width * (1 - there->first / Usage::Trail::Length), width, at);
                }
                else card.Readout.Visibility(Visibility::Collapsed);
            }
            card.Caption.Text(caption);
        }
    }

    void MainWindow::PointAtMinute(size_t card, double ago)
    {
        m_pcCards[card].Ago = ago;
        DrawPc();
    }

    int MainWindow::ColourOf(std::wstring const& trail) const
    {
        auto colour = m_colours.find(trail);
        return colour == m_colours.end() ? 0 : colour->second;
    }

    void MainWindow::DrawReadout(size_t index, double ago, double at, double width, double now)
    {
        auto& card = m_pcCards[index];
        size_t which = index == 0 ? 0 : index == 1 ? 1 : 2;
        struct Line
        {
            double Value;
            std::wstring Name, Trail;
        };
        std::vector<Line> lines;
        for (auto const& project : m_services->Projects)
        {
            auto name = L"project:" + std::to_wstring(project.Id);
            auto trails = m_trails.find(name);
            if (trails == m_trails.end()) continue;
            // Not what it was at another time.
            if (auto was = trails->second[which].Near(now, ago); was && std::abs(was->first - ago) < 5)
                lines.push_back({ was->second, Strings::Project(project.Folder, true), name });
        }
        // The highest line first.
        std::stable_sort(lines.begin(), lines.end(), [](auto const& a, auto const& b) { return a.Value > b.Value; });
        StackPanel rows;
        for (auto const& line : lines)
        {
            Grid row;
            row.ColumnSpacing(8);
            for (int i = 0; i < 3; ++i)
            {
                ColumnDefinition column;
                column.Width(GridLength{ i == 1 ? 1.0 : 0.0, i == 1 ? GridUnitType::Star : GridUnitType::Auto });
                row.ColumnDefinitions().Append(column);
            }
            Shapes::Rectangle key;
            Dress(key, ColourOf(line.Trail));
            key.StrokeThickness(0);
            key.Width(12);
            key.Height(3);
            key.VerticalAlignment(VerticalAlignment::Center);
            TextBlock name, value;
            name.Text(line.Name);
            name.MaxWidth(160);
            name.TextTrimming(TextTrimming::CharacterEllipsis);
            name.Style(Look(L"SecondaryCaption"));
            value.Text(index == 1 ? Usage::Bytes(line.Value) : Usage::Percent(line.Value));
            value.Style(Look(L"CaptionTextBlockStyle"));
            value.FontSize(name.FontSize());
            Grid::SetColumn(name, 1);
            Grid::SetColumn(value, 2);
            row.Children().Append(key);
            row.Children().Append(name);
            row.Children().Append(value);
            rows.Children().Append(row);
        }
        card.Readout.Child(rows);
        card.Readout.Visibility(lines.empty() ? Visibility::Collapsed : Visibility::Visible);
        if (lines.empty()) return;
        // On the side of the pointer where there is room.
        card.Readout.Measure({ std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity() });
        double wide = card.Readout.DesiredSize().Width;
        Canvas::SetLeft(card.Readout, at + 10 + wide <= width ? at + 10 : (std::max)(at - 10 - wide, 0.0));
        Canvas::SetTop(card.Readout, 4);
    }

    void MainWindow::OnUseSize(Windows::Foundation::IInspectable const&, SizeChangedEventArgs const&)
    {
        PlaceUse();
        DrawUse();
    }

    void MainWindow::PlaceUse()
    {
        auto page = UsePage().ActualWidth(), inside = (std::min)(page - Sides, Most);
        m_useWide = page >= Wide;
        m_useMore = std::clamp((inside - Three) / 3, 0.0, 90.0);
        bool heat = m_services && m_services->Settings.ShowHeat;
        uint32_t across = heat ? (inside >= Four ? 4 : 2) : inside >= Three ? 3 : 2;
        auto cards = UseCards();
        if (!m_pcCards[Heat].Whole || (m_useAcross == across && m_useHeat == heat)) return;
        m_useAcross = across;
        m_useHeat = heat;
        cards.ColumnDefinitions().Clear();
        cards.RowDefinitions().Clear();
        cards.ColumnSpacing(Gap);
        cards.RowSpacing(Gap);
        for (uint32_t i = 0; i < across; ++i) cards.ColumnDefinitions().Append(Share(1));
        for (uint32_t i = 0; i < (heat && across == 2 ? 3u : 2u); ++i)
        {
            RowDefinition row;
            row.Height(GridLength{ 0, GridUnitType::Auto });
            cards.RowDefinitions().Append(row);
        }
        // The graphs in the order of the rings, and the disk by itself below
        // them; without the temperature, two and two have no room left over.
        std::vector<int> order{ Cpu, Memory, Gpu };
        if (heat) order.insert(order.begin() + 1, Heat);
        bool below = heat || across == 3;
        order.insert(below ? order.end() : order.begin() + 2, Disk);
        m_pcCards[Heat].Whole.Visibility(heat ? Visibility::Visible : Visibility::Collapsed);
        for (size_t i = 0; i < order.size(); ++i)
        {
            auto const& card = m_pcCards[order[i]].Whole;
            Grid::SetRow(card, static_cast<int>(i / across));
            Grid::SetColumn(card, static_cast<int>(i % across));
            Grid::SetColumnSpan(card, below && order[i] == Disk ? across : 1);
        }
    }
}
