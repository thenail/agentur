#include "pch.h"
#include "MainWindow.xaml.h"
#include "Native/Editor.h"
#include "Icons.h"
#include "Link.h"
#include "Rings.h"
#include "Strings.h"
#include "Times.h"

// What the agents take of the PC, and the limits to it, in the window
// (DESIGN.md section 8, "Resource use").

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Ui = ::Agentur::Core::Ui;
namespace Usage = ::Agentur::Core::Usage;
using RowKind = Ui::Row::Kind;
using LineKind = Ui::UsageRow::Kind;

namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr double StopWidth = 40, TrailWidth = 80;
        constexpr double Nothing = std::numeric_limits<double>::quiet_NaN();

        std::wstring Say(wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }
        Style Look(wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Style>(); }
        std::wstring KeyOfLine(Ui::UsageRow const& row) { return std::to_wstring(static_cast<int>(row.Is)) + L":" + row.Id; }
    }

    // ------------------------------------------------------ who is looking

    void MainWindow::Watch()
    {
        if (!m_services) return;
        bool on = m_seen;
        if (std::exchange(m_watching, on) == on) return;
        // What was measured then is not how it is the next time.
        if (!on) m_services->Usage = {};
        Ask(Link::Type::WatchUse, { { L"on", on } });
    }

    void MainWindow::PlaceMeters()
    {
        constexpr double Widest = 480, Narrowest = 240;
        bool search = SearchArea().Visibility() == Visibility::Visible, heat = HeatMeter().Visibility() == Visibility::Visible;
        // Beside the search box there is room to move the window by. What is
        // left when the box is at its narrowest:
        double room = Root().ActualWidth() - (search ? 410 + Narrowest : 430);
        // The plans stay longer than the PC, which Task Manager has too.
        double plansTake = 126.0 * m_plans.size();
        bool plans = !m_plans.empty() && room >= plansTake;
        if (plans) room -= plansTake;
        double named = heat ? 390 : 316, bare = heat ? 200 : 166;
        bool meters = room >= bare, names = room >= named;
        if (meters) room -= names ? named : bare;
        SearchArea().Width(std::clamp(Narrowest + room, Narrowest, Widest));
        for (auto const& label : { CpuLabel(), HeatLabel(), MemoryLabel(), DiskLabel(), GpuLabel() })
            label.Visibility(names ? Visibility::Visible : Visibility::Collapsed);
        Plans().Visibility(plans ? Visibility::Visible : Visibility::Collapsed);
        Meters().Visibility(meters ? Visibility::Visible : Visibility::Collapsed);
        PlansEnd().Visibility(plans && meters ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::OnMeters(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        // A second click closes it again.
        if (m_page == Shown::Use) return GoBack();
        ShowUse();
    }

    fire_and_forget MainWindow::MeasureAsync()
    {
        // The graphics card may take longer to read than the time between.
        if ((Meters().Visibility() == Visibility::Collapsed && m_page != Shown::Use && m_page != Shown::Settings) || std::exchange(m_measuring, true)) co_return;
        auto strong = get_strong();
        auto pc = m_pc;
        bool wanted = m_services && m_services->Settings.ShowHeat;
        apartment_context ui;
        co_await resume_background();
        auto now = pc->Read(wanted);
        co_await ui;
        m_measuring = false;
        if (!m_seen) co_return;
        KeepPc(now);
        std::wstring all;
        auto show = [&](StackPanel const& meter, Shapes::Path const& ring, TextBlock const& number, double percent, std::wstring const& words)
        {
            // What Windows does not tell has no ring.
            meter.Visibility(percent < 0 ? Visibility::Collapsed : Visibility::Visible);
            if (percent < 0) return;
            ::Agentur::Rings::Draw(ring, percent);
            number.Text(std::to_wstring(std::lround(percent)));
            auto look = Look(percent >= 90 ? L"RingArcHigh" : L"RingArc");
            if (ring.Style() != look) ring.Style(look);
            all += (all.empty() ? L"" : L"\n") + words;
        };
        show(CpuMeter(), CpuRing(), CpuNumber(), now.Cpu, L"CPU " + Usage::Percent(now.Cpu));
        std::wstring heat;
        if (now.Heat)
        {
            auto degrees = [](double value) { return std::to_wstring(std::lround(value)) + L" \x00B0" L"C"; };
            heat = Say(L"CpuHeat", { Say(L"UseOf", { degrees(now.Heat->Hottest), degrees(now.Heat->Most) }) });
            for (size_t i = 0; i < now.Heat->Cores.size(); ++i)
                heat += (i % 4 ? L" \x00B7 " : L"\n    ") + Say(L"CoreHeat", { std::to_wstring(i + 1), degrees(now.Heat->Cores[i]) });
        }
        bool had = HeatMeter().Visibility() == Visibility::Visible;
        show(HeatMeter(), HeatRing(), HeatNumber(), now.Heat ? now.Heat->Percent() : -1, heat);
        if (wanted && !now.Heat)
        {
            // The user asked for it, so its place is there, and the tip says what is missing.
            HeatMeter().Visibility(Visibility::Visible);
            ::Agentur::Rings::Draw(HeatRing(), 0);
            HeatNumber().Text(L"\x2013");
        }
        if (had != wanted) PlaceMeters();
        HeatStart().Visibility(now.HeatProgram.empty() ? Visibility::Collapsed : Visibility::Visible);
        show(MemoryMeter(), MemoryRing(), MemoryNumber(), now.Memory, Say(L"UseMemory", { Usage::Percent(now.Memory) + L" \x00B7 " + Usage::Bytes(now.MemoryUsed) }));
        std::wstring drives;
        for (auto const& drive : now.Drives)
            drives += (drives.empty() ? L"" : L"\n") + Strings::Get(L"MeterDisk") + L" " + drive.Name + L" " + Say(L"DiskFree", { Usage::Bytes(drive.Size - drive.Used), Usage::Bytes(drive.Size) });
        show(DiskMeter(), DiskRing(), DiskNumber(), now.Drives.empty() ? -1 : now.Drives.front().Percent, drives);
        show(GpuMeter(), GpuRing(), GpuNumber(), now.Gpu, L"GPU " + Usage::Percent(now.Gpu));
        if (wanted && !now.Heat) all += L"\n" + Strings::Get(L"HeatNeeds");
        // The same tip each time, or it would close while it is read.
        auto tip = ToolTipService::GetToolTip(Meters()).try_as<ToolTip>();
        if (!tip) ToolTipService::SetToolTip(Meters(), tip = ToolTip());
        tip.Content(box_value(all));
        Automation::AutomationProperties::SetName(Meters(), Strings::Get(L"ResourceUse"));
        Automation::AutomationProperties::SetHelpText(Meters(), all);
    }

    fire_and_forget MainWindow::StartHeatAsync()
    {
        auto program = m_pcNow.HeatProgram;
        if (program.empty()) co_return;
        // Windows asks the user first, and that can take its time.
        co_await resume_background();
        ::Agentur::Native::StartHeat(program);
    }

    void MainWindow::OnHeatStart(IInspectable const&, RoutedEventArgs const&) { StartHeatAsync(); }

    void MainWindow::OnUse()
    {
        KeepTrails();
        // This comes every other second, and what is on the left side and
        // whether Windows takes the limits seldom changes.
        if (std::exchange(m_takesDrawn, m_services->Takes) != m_services->Takes || std::exchange(m_refusedDrawn, m_services->LimitRefused) != m_services->LimitRefused)
        {
            if (m_tokensProject && m_tokensKnown) DrawTokens();
            DrawSoon();
        }
        if (m_page == Shown::Use) DrawUse();
        if (auto drawn = m_drawn.find(m_tip); drawn != m_drawn.end()) SetTip(m_tip, drawn->second);
        if (auto use = m_services->Usage.Projects.find(m_limiting); m_limitNow && use != m_services->Usage.Projects.end())
        {
            m_limitNow.Text(Strings::Format(L"LimitsMemoryNow", { Usage::Bytes(use->second.Reserved) }));
            m_limitNow.Visibility(Visibility::Visible);
        }
    }

    void MainWindow::SetTip(std::wstring const& key, Drawn& drawn)
    {
        auto const& row = drawn.Shows;
        if (row.Is != RowKind::Conversation && row.Is != RowKind::Terminal && row.Is != RowKind::Project) return;
        if (!drawn.Tip)
        {
            drawn.Tip = ToolTip();
            drawn.Tip.Opened([this, key](auto&&, auto&&)
            {
                m_tip = key;
                if (auto drawn = m_drawn.find(key); drawn != m_drawn.end()) SetTip(key, drawn->second);
            });
            drawn.Tip.Closed([this, key](auto&&, auto&&)
            {
                if (m_tip == key) m_tip.clear();
            });
            ToolTipService::SetToolTip(drawn.Item, drawn.Tip);
        }
        auto text = row.Tip;
        Usage::Use const* use = nullptr;
        auto const& shares = m_services->Usage;
        if (m_tip == key && row.Is == RowKind::Project)
        {
            if (auto found = shares.Whole.find(std::stoll(row.Id)); found != shares.Whole.end()) use = &found->second;
        }
        else if (m_tip == key)
            for (auto const& each : shares.Conversations)
                if (each.Id == row.Id) use = &each.Takes;
        if (use) text += L"\n" + Usage::Line(*use, Say);
        if (unbox_value_or<hstring>(drawn.Tip.Content(), L"") != text) drawn.Tip.Content(box_value(text));
    }

    // ------------------------------------------------------------- the page

    void MainWindow::ShowUse(std::wstring const& conversation, std::wstring const& project)
    {
        if (!conversation.empty())
        {
            m_useOpen.insert(conversation);
            if (auto status = Status(conversation))
                if (auto of = status->Find(L"project")) m_useClosed.erase(std::to_wstring(static_cast<long long>(of->AsNumber().value_or(0))));
        }
        m_useClosed.erase(project);
        m_syncing = true;
        Nav().SelectedItem(nullptr);
        m_syncing = false;
        ShowPage(Shown::Use);
        DrawPc();
        DrawUse();
        MeasureAsync();
    }

    void MainWindow::PlaceFigures(Grid const& line, std::array<TextBlock, 3> const& figures)
    {
        // The same everywhere, so that the figures stand under each other.
        for (int i = 0; i < 5; ++i) line.ColumnDefinitions().Append(ColumnDefinition());
        WidenFigures(line);
        for (int i = 0; i < 3; ++i)
        {
            Grid::SetColumn(figures[i], i + 1);
            figures[i].HorizontalAlignment(HorizontalAlignment::Right);
            figures[i].VerticalAlignment(VerticalAlignment::Center);
        }
    }

    void MainWindow::WidenFigures(Grid const& line) const
    {
        double const widths[]{ 0, m_useWide ? 200.0 + m_useMore : 60.0, m_useWide ? 170.0 + m_useMore : 92.0, m_useWide ? 150.0 + m_useMore : 56.0, StopWidth };
        for (uint32_t i = 0; i < 5; ++i)
            line.ColumnDefinitions().GetAt(i).Width(widths[i] > 0 ? GridLength{ widths[i], GridUnitType::Pixel } : GridLength{ 1, GridUnitType::Star });
    }

    void MainWindow::DrawUse()
    {
        if (UseHead().ColumnDefinitions().Size() == 0)
        {
            PlaceFigures(UseHead(), { UseCpuHead(), UseMemoryHead(), UseGpuHead() });
            for (auto const& head : { UseCpuHead(), UseMemoryHead(), UseGpuHead() }) head.VerticalAlignment(VerticalAlignment::Bottom);
        }
        WidenFigures(UseHead());
        // One scale for all in a column, so that they can be compared, and
        // not so fine that next to nothing looks like much. The rest of the
        // PC has none: beside it the projects would all be flat.
        std::array<double, 3> tops{ 10, 1024.0 * 1024 * 1024, 10 };
        for (auto const& [name, trails] : m_trails)
            for (size_t i = 0; i < 3; ++i)
                if (auto range = trails[i].Range(m_sharesAt)) tops[i] = (std::max)(tops[i], range->second);

        auto rows = Ui::UsageRows(m_services->Usage, m_services->Projects, m_services->Conversations, m_useClosed, m_useOpen, Say);
        // Measured, and there was nothing of a project.
        UseNothing().Visibility(!rows.empty() && rows[0].Is == LineKind::Own ? Visibility::Visible : Visibility::Collapsed);

        std::set<std::wstring> keys;
        auto list = UseList().Children();
        uint32_t at = 0;
        int colour = 0;
        for (auto const& row : rows)
        {
            auto key = KeyOfLine(row);
            keys.insert(key);
            auto& line = m_useLines[key];
            bool turns = !row.Folds.empty();
            if (!line.Whole)
            {
                Grid inside;
                for (auto& each : line.Figures)
                {
                    each = TextBlock();
                    if (row.Is == LineKind::Program) each.Style(Look(L"SecondaryText"));
                }
                PlaceFigures(inside, line.Figures);
                for (auto const& each : line.Figures) inside.Children().Append(each);
                line.Inside = inside;
                // As far in as those in a button, which has a border.
                if (!turns) inside.Margin(Thickness{ 1, 0, 1, 0 });
                if (row.Is != LineKind::Program && row.Is != LineKind::Rest)
                    for (int i = 0; i < 3; ++i)
                    {
                        auto& trail = line.Trails[i] = MakeTrail(28);
                        trail.Whole.Margin(Thickness{ 20, 0, 0, 0 });
                        trail.Whole.HorizontalAlignment(HorizontalAlignment::Left);
                        trail.Whole.VerticalAlignment(VerticalAlignment::Center);
                        Grid::SetColumn(trail.Whole, i + 1);
                        inside.Children().Append(trail.Whole);
                    }

                line.Title = TextBlock();
                line.Title.TextTrimming(TextTrimming::CharacterEllipsis);
                line.Title.VerticalAlignment(VerticalAlignment::Center);
                Grid front;
                front.ColumnSpacing(8);
                for (int i = 0; i < 4; ++i)
                {
                    ColumnDefinition column;
                    column.Width(GridLength{ i == 3 ? 1.0 : 0.0, i == 3 ? GridUnitType::Star : GridUnitType::Auto });
                    front.ColumnDefinitions().Append(column);
                }
                line.Front = front;
                if (turns)
                {
                    line.Arrow = FontIcon();
                    line.Arrow.FontSize(10);
                    line.Arrow.Width(10);
                    line.Arrow.Style(Look(L"SecondaryIcon"));
                    front.Children().Append(line.Arrow);
                }
                if (row.Is == LineKind::Rest)
                {
                    FontIcon icon;
                    icon.Glyph(L"\xE7F4");
                    icon.FontSize(16);
                    icon.Style(Look(L"SecondaryIcon"));
                    Grid::SetColumn(icon, 1);
                    front.Children().Append(icon);
                }
                if (row.Is == LineKind::Project || row.Is == LineKind::Own)
                {
                    auto icon = ::Agentur::Icons::Get(row.Is == LineKind::Project ? L"folder" : L"chat");
                    icon.Width(16);
                    icon.Height(16);
                    if (row.Is == LineKind::Own) icon.Margin(Thickness{ 10, 0, 0, 0 });
                    Grid::SetColumn(icon, 1);
                    front.Children().Append(icon);
                }
                if (row.Is == LineKind::Program) line.Title.Style(Look(L"SecondaryText"));
                if (row.Is == LineKind::Project || row.Is == LineKind::Own || row.Is == LineKind::Rest)
                {
                    line.Dot = Shapes::Ellipse();
                    // It has no lines, but its name stands below the others.
                    if (row.Is == LineKind::Rest) line.Dot.Opacity(0);
                    line.Dot.Width(8);
                    line.Dot.Height(8);
                    line.Dot.StrokeThickness(0);
                    Grid::SetColumn(line.Dot, 2);
                    front.Children().Append(line.Dot);
                }
                Grid::SetColumn(line.Title, 3);
                front.Children().Append(line.Title);
                inside.Children().Append(front);

                line.Whole = Grid();
                line.Whole.MinHeight(row.Is == LineKind::Program ? 28 : 36);
                if (turns)
                {
                    line.Turns = Button();
                    line.Turns.Style(Look(L"UseRow"));
                    line.Turns.Content(inside);
                    line.Turns.Click([this, key](auto&&, auto&&)
                    {
                        auto line = m_useLines.find(key);
                        if (line == m_useLines.end()) return;
                        auto name = line->second.Shows.Folds;
                        auto& set = line->second.Shows.FromStart ? m_useClosed : m_useOpen;
                        if (!set.erase(name)) set.insert(name);
                        DrawUse();
                    });
                    line.Whole.Children().Append(line.Turns);
                }
                else line.Whole.Children().Append(inside);
                if (row.Is == LineKind::Conversation)
                {
                    line.Stops = Button();
                    line.Stops.Style(Look(L"SubtleButton"));
                    line.Stops.Width(32);
                    line.Stops.Height(32);
                    line.Stops.HorizontalAlignment(HorizontalAlignment::Right);
                    auto icon = ::Agentur::Icons::Get(L"stop");
                    icon.Width(16);
                    icon.Height(16);
                    line.Stops.Content(icon);
                    line.Stops.Click([this, id = row.Id](auto&&, auto&&) { EndAgentAsync(id); });
                    line.Whole.Children().Append(line.Stops);
                }
            }
            if (!(line.Shows == row))
            {
                line.Title.Text(row.Title);
                line.Front.Margin(Thickness{ row.Depth == 2 ? 74.0 : row.Depth == 0 ? 8.0 : row.Is == LineKind::Program ? 50.0 : 32.0, 0, 8, 0 });
                line.Figures[0].Text(row.Cpu);
                line.Figures[1].Text(row.Memory);
                line.Figures[2].Text(row.Gpu);
                if (line.Arrow) line.Arrow.Glyph(row.Open ? L"\xE70D" : L"\xE76C");
                if (line.Turns) Automation::AutomationProperties::SetName(line.Turns, row.Spoken + L", " + Strings::Get(row.Open ? L"SpokenOpen" : L"SpokenClosed"));
                else Automation::AutomationProperties::SetName(line.Whole, row.Spoken);
                if (line.Stops)
                {
                    auto name = Strings::Format(L"UseStop", { row.Title });
                    ToolTipService::SetToolTip(line.Stops, box_value(name));
                    Automation::AutomationProperties::SetName(line.Stops, name);
                }
                line.Shows = row;
            }
            WidenFigures(line.Inside);
            // What is under a project has its colour.
            if (row.Is == LineKind::Project) colour = ColourOf(row.Trail);
            else if (row.Is == LineKind::Own) colour = 0;
            if (line.Dot) line.Dot.Style(Look((L"Trail" + std::to_wstring(colour)).c_str()));
            if (auto trails = m_trails.find(row.Trail); line.Trails[0].Whole && trails != m_trails.end())
            {
                auto tip = row.Title + L"\n" + Strings::Get(L"UseMinute");
                for (size_t i = 0; i < 3; ++i)
                {
                    auto const& trail = trails->second[i];
                    auto range = trail.Range(m_sharesAt);
                    line.Trails[i].Whole.Visibility(m_useWide && range ? Visibility::Visible : Visibility::Collapsed);
                    if (m_useWide)
                    {
                        line.Trails[i].Whole.Width(TrailWidth + m_useMore);
                        DrawTrail(line.Trails[i], trail, m_sharesAt, TrailWidth + m_useMore, tops[i], colour);
                    }
                    if (!range) continue;
                    auto low = i == 1 ? Usage::Bytes(range->first) : Usage::Percent(range->first), high = i == 1 ? Usage::Bytes(range->second) : Usage::Percent(range->second);
                    auto from = low == high ? low : low + L" \x2013 " + high;
                    tip += L"\n" + (i == 1 ? Say(L"UseMemory", { from }) : (i == 0 ? L"CPU " : L"GPU ") + from);
                }
                if (!line.Tip)
                {
                    line.Tip = ToolTip();
                    if (line.Turns) ToolTipService::SetToolTip(line.Turns, line.Tip);
                    else ToolTipService::SetToolTip(line.Whole, line.Tip);
                }
                line.Tip.Content(box_value(tip));
            }
            // Only what is not in its place is moved: the rest keeps the
            // focus and stands still under the pointer.
            if (at >= list.Size() || list.GetAt(at) != line.Whole)
            {
                uint32_t now = 0;
                if (list.IndexOf(line.Whole, now)) list.RemoveAt(now);
                list.InsertAt((std::min)(at, list.Size()), line.Whole);
            }
            ++at;
        }
        while (list.Size() > at) list.RemoveAtEnd();
        std::erase_if(m_useLines, [&](auto const& each) { return !keys.contains(each.first); });
    }

    fire_and_forget MainWindow::EndAgentAsync(std::wstring id)
    {
        auto strong = get_strong();
        auto status = Status(id);
        if (!status) co_return;
        // What runs, so that nobody ends a server without knowing.
        std::wstring running;
        for (auto const& part : m_services->Usage.Conversations)
            if (part.Id == id)
                for (auto const& program : part.Programs)
                    if (!program.Name.empty()) running += (running.empty() ? L"" : L", ") + program.Name + (program.Count > 1 ? L" \x00D7" + std::to_wstring(program.Count) : L"");
        auto title = TextOf(*status, L"title");
        if (title.empty()) title = Strings::Get(L"NewConversation");
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Format(L"UseStopTitle", { title })));
        TextBlock text;
        text.TextWrapping(TextWrapping::Wrap);
        text.Text(Strings::Format(L"UseStopText", { running.empty() ? ::Agentur::Core::Agents::Of(TextOf(*status, L"agent")).Names.Agent : running }));
        dialog.Content(text);
        dialog.PrimaryButtonText(Strings::Get(L"UseStopYes"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Close);
        if (co_await dialog.ShowAsync() == ContentDialogResult::Primary) Ask(Link::Type::EndAgent, { { L"id", id } });
    }

    // --------------------------------------------------------------- limits

    fire_and_forget MainWindow::LimitAsync(long long id)
    {
        auto strong = get_strong();
        auto found = std::find_if(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == id; });
        if (found == m_services->Projects.end() || m_limiting) co_return;
        auto project = *found;

        auto box = [](wchar_t const* header, int value, double least, double most)
        {
            NumberBox made;
            made.Header(box_value(Strings::Get(header)));
            made.PlaceholderText(Strings::Get(L"LimitsNone"));
            made.Minimum(least);
            made.Maximum(most);
            made.Value(value ? value : Nothing);
            made.HorizontalAlignment(HorizontalAlignment::Left);
            made.MinWidth(160);
            return made;
        };
        MEMORYSTATUSEX pc{ sizeof(pc) };
        GlobalMemoryStatusEx(&pc);
        auto cpu = box(L"LimitsCpu", project.CpuLimit, ::Agentur::Core::AppSettings::MinCpuLimit, 100);
        auto memory = box(L"LimitsMemory", project.MemoryLimit, 1, (std::max)(1.0, std::ceil(static_cast<double>(pc.ullTotalPhys) / (1ull << 30))));
        CheckBox full;
        full.Content(box_value(Strings::Get(L"LimitsFull")));
        full.IsChecked(project.FullSpeed);
        auto caption = [](std::wstring const& words)
        {
            TextBlock text;
            text.Text(words);
            text.TextWrapping(TextWrapping::Wrap);
            text.Style(Look(L"SecondaryCaption"));
            return text;
        };
        m_limitNow = caption(L"");
        m_limitNow.Visibility(Visibility::Collapsed);
        StackPanel all, amount;
        amount.Spacing(4);
        amount.Children().Append(memory);
        amount.Children().Append(caption(Strings::Get(L"LimitsMemoryText")));
        amount.Children().Append(m_limitNow);
        all.Spacing(16);
        all.Children().Append(cpu);
        all.Children().Append(full);
        all.Children().Append(amount);

        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Format(L"LimitsTitle", { Strings::Project(project.Folder) })));
        dialog.Content(all);
        dialog.PrimaryButtonText(Strings::Get(L"LimitsSave"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        m_limiting = id;
        auto result = co_await dialog.ShowAsync();
        m_limiting = 0;
        m_limitNow = nullptr;
        if (result != ContentDialogResult::Primary) co_return;
        auto of = [](NumberBox const& each) { return std::isnan(each.Value()) ? 0.0 : each.Value(); };
        Ask(Link::Type::LimitProject, { { L"project", static_cast<double>(id) }, { L"cpuLimit", of(cpu) }, { L"memoryLimit", of(memory) }, { L"fullSpeed", full.IsChecked().GetBoolean() } });
    }
}
