#include "pch.h"
#include "MainWindow.xaml.h"
#include "Icons.h"
#include "Link.h"
#include "Strings.h"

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
        constexpr double StopWidth = 40;
        constexpr double Nothing = std::numeric_limits<double>::quiet_NaN();

        std::wstring Say(wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }
        Style Look(wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Style>(); }
        std::wstring KeyOfLine(Ui::UsageRow const& row) { return std::to_wstring(static_cast<int>(row.Is)) + L":" + row.Id; }
    }

    // ------------------------------------------------------ who is looking

    void MainWindow::Watch()
    {
        if (!m_services) return;
        bool on = m_seen && (m_page == Shown::Use || !m_tip.empty() || m_limiting);
        if (std::exchange(m_watching, on) == on) return;
        // What was measured then is not how it is the next time.
        if (!on) m_services->Usage = {};
        Ask(Link::Type::WatchUse, { { L"on", on } });
    }

    void MainWindow::OnUse()
    {
        // Whether Windows takes its limits.
        if (m_tokensProject && m_tokensKnown) DrawTokens();
        DrawSoon();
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
        if (row.Is != RowKind::Conversation && row.Is != RowKind::Project) return;
        if (!drawn.Tip)
        {
            drawn.Tip = ToolTip();
            drawn.Tip.Opened([this, key](auto&&, auto&&)
            {
                auto drawn = m_drawn.find(key);
                if (drawn == m_drawn.end()) return;
                auto const& row = drawn->second.Shows;
                auto runs = [&](Value const& each)
                {
                    auto project = each.Find(L"project");
                    return IsSet(each, L"runs") && (row.Is == RowKind::Conversation ? TextOf(each, L"id") == row.Id : project && project->AsNumber() == std::stod(row.Id));
                };
                if (std::none_of(m_services->Conversations.begin(), m_services->Conversations.end(), runs)) return;
                m_tip = key;
                Watch();
            });
            drawn.Tip.Closed([this, key](auto&&, auto&&)
            {
                if (m_tip != key) return;
                m_tip.clear();
                Watch();
            });
            ToolTipService::SetToolTip(drawn.Item, drawn.Tip);
        }
        auto text = row.Tip;
        Usage::Use const* use = nullptr;
        auto const& shares = m_services->Usage;
        if (m_tip == key && row.Is == RowKind::Project)
        {
            if (auto found = shares.Projects.find(std::stoll(row.Id)); found != shares.Projects.end()) use = &found->second;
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
        DrawUse();
    }

    void MainWindow::PlaceFigures(Grid const& line, std::array<TextBlock, 3> const& figures)
    {
        // The same everywhere, so that the figures stand under each other.
        for (double width : { 0.0, 130.0, 90.0, 80.0, StopWidth })
        {
            ColumnDefinition column;
            column.Width(width > 0 ? GridLength{ width, GridUnitType::Pixel } : GridLength{ 1, GridUnitType::Star });
            line.ColumnDefinitions().Append(column);
        }
        for (int i = 0; i < 3; ++i)
        {
            Grid::SetColumn(figures[i], i + 1);
            figures[i].HorizontalAlignment(HorizontalAlignment::Right);
            figures[i].VerticalAlignment(VerticalAlignment::Center);
        }
    }

    void MainWindow::DrawUse()
    {
        if (UseHead().ColumnDefinitions().Size() == 0)
        {
            PlaceFigures(UseHead(), { UseCpuHead(), UseMemoryHead(), UseGpuHead() });
            for (auto const& head : { UseCpuHead(), UseMemoryHead(), UseGpuHead() }) head.VerticalAlignment(VerticalAlignment::Bottom);
        }

        auto rows = Ui::UsageRows(m_services->Usage, m_services->Projects, m_services->Conversations, m_useClosed, m_useOpen, Say);
        // Measured, and there was nothing but Agentur.
        UseNothing().Visibility(rows.size() == 1 && rows[0].Is == LineKind::Own ? Visibility::Visible : Visibility::Collapsed);

        std::set<std::wstring> keys;
        auto list = UseList().Children();
        uint32_t at = 0;
        for (auto const& row : rows)
        {
            auto key = KeyOfLine(row);
            keys.insert(key);
            auto& line = m_useLines[key];
            bool turns = row.Is == LineKind::Project || row.Is == LineKind::Conversation;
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

                StackPanel name;
                name.Orientation(Orientation::Horizontal);
                name.Spacing(8);
                line.Title = TextBlock();
                line.Title.TextTrimming(TextTrimming::CharacterEllipsis);
                line.Title.VerticalAlignment(VerticalAlignment::Center);
                Grid front;
                front.ColumnSpacing(8);
                for (int i = 0; i < 3; ++i)
                {
                    ColumnDefinition column;
                    column.Width(GridLength{ i == 2 ? 1.0 : 0.0, i == 2 ? GridUnitType::Star : GridUnitType::Auto });
                    front.ColumnDefinitions().Append(column);
                }
                front.Margin(Thickness{ row.Is == LineKind::Conversation ? 32.0 : row.Is == LineKind::Program ? 58.0 : 8.0, 0, 8, 0 });
                if (turns)
                {
                    line.Arrow = FontIcon();
                    line.Arrow.FontSize(10);
                    line.Arrow.Width(10);
                    line.Arrow.Style(Look(L"SecondaryIcon"));
                    front.Children().Append(line.Arrow);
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
                Grid::SetColumn(line.Title, 2);
                front.Children().Append(line.Title);
                inside.Children().Append(front);

                line.Whole = Grid();
                line.Whole.MinHeight(row.Is == LineKind::Program ? 28 : 36);
                if (turns)
                {
                    line.Turns = Button();
                    line.Turns.Style(Look(L"UseRow"));
                    line.Turns.Content(inside);
                    line.Turns.Click([this, id = row.Id, project = row.Is == LineKind::Project](auto&&, auto&&)
                    {
                        auto& set = project ? m_useClosed : m_useOpen;
                        if (!set.erase(id)) set.insert(id);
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
        dialog.Title(box_value(Strings::Format(L"LimitsTitle", { ::Agentur::Core::Chat::FileName(project.Folder) })));
        dialog.Content(all);
        dialog.PrimaryButtonText(Strings::Get(L"LimitsSave"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        m_limiting = id;
        Watch();
        auto result = co_await dialog.ShowAsync();
        m_limiting = 0;
        m_limitNow = nullptr;
        Watch();
        if (result != ContentDialogResult::Primary) co_return;
        auto of = [](NumberBox const& each) { return std::isnan(each.Value()) ? 0.0 : each.Value(); };
        Ask(Link::Type::LimitProject, { { L"project", static_cast<double>(id) }, { L"cpuLimit", of(cpu) }, { L"memoryLimit", of(memory) }, { L"fullSpeed", full.IsChecked().GetBoolean() } });
    }
}
