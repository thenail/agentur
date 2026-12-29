#include "pch.h"
#include "MainWindow.xaml.h"
#include "Central.h"
#include "Chat/Words.h"
#include "Native/Editor.h"
#include "Link.h"
#include "Rings.h"
#include "Strings.h"
#include "Times.h"
#include "Trace.h"

// How much of the plan with each agent's maker is used: a ring for each in the
// title bar, and the page about them that a click opens (DESIGN.md section 8, "Plan usage").

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Agents = ::Agentur::Core::Agents;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Usage = ::Agentur::Core::Usage;

namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr double TipWidth = 260, SectionWidth = 400;

        std::wstring Say(wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }
        Style Look(wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Style>(); }

        TextBlock Text(std::wstring const& what, wchar_t const* look)
        {
            TextBlock one;
            one.Text(what);
            one.Style(Look(look));
            one.TextWrapping(TextWrapping::Wrap);
            return one;
        }

        /// Something on the left, and what belongs to it at the right edge.
        Grid Pair(TextBlock const& left, TextBlock const& right)
        {
            Grid both;
            both.ColumnSpacing(12);
            for (auto type : { GridUnitType::Star, GridUnitType::Auto })
            {
                ColumnDefinition column;
                column.Width(GridLength{ 1, type });
                both.ColumnDefinitions().Append(column);
            }
            Grid::SetColumn(right, 1);
            both.Children().Append(left);
            both.Children().Append(right);
            return both;
        }

        std::wstring Percent(int percent) { return std::to_wstring(percent) + L" %"; }

        /// Each limit with a bar, as in Claude Code's extension for VS Code.
        void AddLimits(StackPanel const& all, Usage::PlanWords const& words, double width)
        {
            for (auto const& line : words.Lines)
            {
                Grid bar;
                Border track, fill;
                track.Style(Look(L"PlanTrack"));
                fill.Style(Look(line.High ? L"PlanFillHigh" : L"PlanFill"));
                // A little is seen as a little, not as nothing.
                fill.Width(line.Percent ? (std::max)(4.0, width * line.Percent / 100) : 0);
                bar.Children().Append(track);
                bar.Children().Append(fill);

                StackPanel one;
                one.Spacing(4);
                one.Children().Append(Pair(Text(line.Name, L"CaptionTextBlockStyle"), Text(Percent(line.Percent), L"CaptionTextBlockStyle")));
                one.Children().Append(bar);
                if (!line.Resets.empty()) one.Children().Append(Text(line.Resets, L"SecondaryCaption"));
                all.Children().Append(one);
            }
        }

        TextBlock Heading(wchar_t const* key)
        {
            auto one = Text(Strings::Get(key), L"BodyStrongTextBlockStyle");
            one.Margin(Thickness{ 0, 14, 0, 0 });
            Automation::AutomationProperties::SetHeadingLevel(one, Automation::Peers::AutomationHeadingLevel::Level2);
            return one;
        }

        void AddParts(StackPanel const& all, std::vector<Usage::Spent> const& parts)
        {
            for (auto const& part : parts)
            {
                StackPanel left;
                left.Children().Append(Text(part.Name, L"CaptionTextBlockStyle"));
                if (!part.More.empty()) left.Children().Append(Text(part.More, L"SecondaryCaption"));
                auto line = Pair(TextBlock(), Text(Percent(part.Percent), L"SecondaryCaption"));
                line.Children().SetAt(0, left);
                all.Children().Append(line);
            }
        }
    }

    void MainWindow::ShowPlans()
    {
        std::set<std::wstring> shown;
        bool changed = false;
        for (auto const& agent : m_services->Agents)
        {
            auto plan = agent.Find(L"plan");
            if (!plan) continue;
            auto const& its = Agents::Of(TextOf(agent, L"id"));
            auto words = Usage::Tell(Usage::Plan::FromJson(*plan), its.Short, ::Agentur::Core::Time::Now(), Say, Strings::Language());
            if (words.Percent < 0) continue;
            shown.insert(its.Id);
            auto& meter = m_plans[its.Id];
            if (!meter.Whole)
            {
                meter.Whole = StackPanel();
                meter.Whole.Orientation(Orientation::Horizontal);
                meter.Whole.Spacing(6);
                meter.Whole.Height(36);
                meter.Whole.Padding(Thickness{ 7, 0, 7, 0 });
                // Or the tip would only come over the ring and the letters.
                meter.Whole.Background(Media::SolidColorBrush(Windows::UI::Color{}));
                meter.Tip = ToolTip();
                ToolTipService::SetToolTip(meter.Whole, meter.Tip);
                Shapes::Ellipse track;
                track.Style(Look(L"RingTrack"));
                meter.Ring = Shapes::Path();
                meter.Ring.Style(Look(L"RingArc"));
                meter.Number = TextBlock();
                meter.Number.Style(Look(L"RingNumber"));
                Automation::AutomationProperties::SetAccessibilityView(meter.Number, Automation::Peers::AccessibilityView::Raw);
                Grid round;
                round.VerticalAlignment(VerticalAlignment::Center);
                round.Children().Append(track);
                round.Children().Append(meter.Ring);
                round.Children().Append(meter.Number);
                meter.Label = TextBlock();
                meter.Label.Style(Look(L"SecondaryCaption"));
                meter.Label.VerticalAlignment(VerticalAlignment::Center);
                meter.Whole.Children().Append(round);
                meter.Whole.Children().Append(meter.Label);
                meter.Section = StackPanel();
                meter.Section.Width(SectionWidth);
                meter.Section.Spacing(10);
                // Always in the same order, whichever answers first.
                auto at = (std::min)(static_cast<uint32_t>(shown.size() - 1), PlanRings().Children().Size());
                PlanRings().Children().InsertAt(at, meter.Whole);
                PlanList().Children().InsertAt(at, meter.Section);
            }
            ::Agentur::Rings::Draw(meter.Ring, words.Percent);
            meter.Number.Text(std::to_wstring(std::lround(words.Percent)));
            auto look = Look(words.High ? L"RingArcHigh" : L"RingArc");
            if (meter.Ring.Style() != look) meter.Ring.Style(look);
            meter.Label.Text(its.Short + L" " + words.Label);
            bool other = std::exchange(meter.Told, words.Tip) != words.Tip;
            meter.Words = std::move(words);
            changed = changed || other;
            if (!other) continue;
            // Only how much is used: the rest is on the page.
            StackPanel tip;
            tip.Width(TipWidth);
            tip.Spacing(10);
            tip.Margin(Thickness{ 2, 4, 2, 6 });
            tip.Children().Append(Text(meter.Words.Title, L"BodyStrongTextBlockStyle"));
            AddLimits(tip, meter.Words, TipWidth);
            meter.Tip.Content(tip);
            if (m_page == Shown::Plans) FillPlan(its.Id);
        }
        for (auto each = m_plans.begin(); each != m_plans.end();)
        {
            if (shown.contains(each->first)) { ++each; continue; }
            uint32_t at = 0;
            if (PlanRings().Children().IndexOf(each->second.Whole, at)) PlanRings().Children().RemoveAt(at);
            if (PlanList().Children().IndexOf(each->second.Section, at)) PlanList().Children().RemoveAt(at);
            each = m_plans.erase(each);
            changed = true;
        }
        if (changed)
        {
            std::wstring told;
            for (auto const& agent : Agents::All())
                if (auto meter = m_plans.find(agent.Id); meter != m_plans.end()) told += (told.empty() ? L"" : L"\n") + meter->second.Words.Tip;
            Automation::AutomationProperties::SetName(Plans(), Strings::Get(L"PlansUse"));
            Automation::AutomationProperties::SetHelpText(Plans(), told);
        }
        PlaceMeters();
    }

    void MainWindow::OnReport(Value const& message)
    {
        auto id = TextOf(message, L"agent");
        auto meter = m_plans.find(id);
        auto report = message.Find(L"report");
        if (meter == m_plans.end() || !report) return;
        auto now = Usage::Report::FromJson(*report);
        bool asking = IsSet(message, L"asking");
        // The same again would only move what is being read.
        if (now == meter->second.Report && asking == meter->second.Asking) return;
        meter->second.Report = std::move(now);
        meter->second.Asking = asking;
        if (m_page == Shown::Plans) FillPlan(id);
    }

    void MainWindow::OnPlans(Windows::Foundation::IInspectable const&, RoutedEventArgs const&)
    {
        // A second click closes it again.
        if (m_page == Shown::Plans) return GoBack();
        ShowPlansPage();
    }

    void MainWindow::OnPlansSize(Windows::Foundation::IInspectable const&, SizeChangedEventArgs const& e)
    {
        auto way = e.NewSize().Width >= 72 + 2 * SectionWidth + 48 ? Orientation::Horizontal : Orientation::Vertical;
        if (PlanList().Orientation() != way) PlanList().Orientation(way);
    }

    void MainWindow::ShowPlansPage()
    {
        m_syncing = true;
        Nav().SelectedItem(nullptr);
        m_syncing = false;
        ShowPage(Shown::Plans);
        for (auto& [id, meter] : m_plans)
        {
            // Until the host has answered.
            meter.Asking = Agents::Of(id).ReportQuestion != nullptr;
            FillPlan(id);
            if (meter.Asking) Ask(Link::Type::LookAtReport, { { L"agent", id } });
        }
    }

    void MainWindow::FillPlan(std::wstring const& id)
    {
        auto& meter = m_plans[id];
        auto const& agent = Agents::Of(id);
        auto const& report = meter.Report;
        auto all = meter.Section;
        all.Children().Clear();
        all.Children().Append(Text(meter.Words.Title, L"SubtitleTextBlockStyle"));

        auto fact = [&](wchar_t const* key, std::wstring const& value)
        {
            if (value.empty()) return;
            auto right = Text(value, L"CaptionTextBlockStyle");
            right.MaxWidth(SectionWidth - 100);
            right.TextAlignment(TextAlignment::Right);
            all.Children().Append(Pair(Text(Strings::Get(key), L"SecondaryCaption"), right));
        };
        if (!report.Email.empty() || !report.Plan.empty())
        {
            all.Children().Append(Heading(L"AccountTitle"));
            fact(L"AccountEmail", report.Email);
            fact(L"AccountOrganization", report.Organization);
            fact(L"AccountPlan", report.Plan);
        }

        all.Children().Append(Heading(L"PlanLimits"));
        AddLimits(all, meter.Words, SectionWidth);
        if (!agent.PlanPage.empty())
        {
            HyperlinkButton page;
            page.Content(box_value(Strings::Format(L"PlanManage", { agent.PlanPage.substr(8, agent.PlanPage.find(L'/', 8) - 8) })));
            page.Padding(Thickness{ 0, 2, 0, 2 });
            page.Click([address = agent.PlanPage](auto&&, auto&&) { ::Agentur::Native::Editor::OpenLink(address); });
            all.Children().Append(page);
        }

        if (agent.ReportQuestion)
        {
            all.Children().Append(Heading(L"SpentTitle"));
            if (report.Told)
            {
                SelectorBar spans;
                spans.Margin(Thickness{ -12, -6, 0, -4 });
                for (auto key : { L"SpentDay", L"TokensWeek" })
                {
                    SelectorBarItem one;
                    one.Text(Strings::Get(key));
                    spans.Items().Append(one);
                }
                spans.SelectedItem(spans.Items().GetAt(meter.Week ? 1 : 0));
                all.Children().Append(spans);

                StackPanel parts;
                parts.Spacing(10);
                all.Children().Append(parts);
                auto fill = [this, parts, id, name = agent.Names.Agent]
                {
                    auto const& meter = m_plans[id];
                    auto const& period = meter.Week ? meter.Report.Week : meter.Report.Day;
                    parts.Children().Clear();
                    parts.Children().Append(Text(Strings::Format(L"SpentAbout", { name }), L"SecondaryCaption"));
                    AddParts(parts, period.Habits);
                    if (period.Habits.empty()) parts.Children().Append(Text(Strings::Get(L"SpentNothing"), L"CaptionTextBlockStyle"));
                    if (!period.Fix.empty())
                    {
                        DropDownButton fix;
                        fix.Content(box_value(Strings::Get(L"SpentFix")));
                        ToolTipService::SetToolTip(fix, box_value(Strings::Get(L"SpentFixTip")));
                        fix.Flyout(Projects([this, id, text = period.Fix](std::wstring const& folder) { FixUsage(id, text, folder); }));
                        parts.Children().Append(fix);
                    }
                    if (period.Extras.empty()) return;
                    parts.Children().Append(Heading(L"SpentExtras"));
                    AddParts(parts, period.Extras);
                };
                fill();
                spans.SelectionChanged([this, id, fill](SelectorBar const& bar, auto&&)
                {
                    uint32_t at = 0;
                    bar.Items().IndexOf(bar.SelectedItem(), at);
                    if (std::exchange(m_plans[id].Week, at == 1) != (at == 1)) fill();
                });
            }
            if (meter.Asking)
            {
                StackPanel wait;
                wait.Orientation(Orientation::Horizontal);
                wait.Spacing(8);
                ProgressRing turns;
                turns.Width(16);
                turns.Height(16);
                turns.MinWidth(16);
                turns.MinHeight(16);
                wait.Children().Append(turns);
                auto words = Text(Strings::Format(L"SpentAsking", { agent.Names.Agent }), L"SecondaryCaption");
                words.MaxWidth(SectionWidth - 24);
                wait.Children().Append(words);
                all.Children().Append(wait);
            }
            else if (!report.Told) all.Children().Append(Text(Strings::Format(L"SpentUnknown", { agent.Names.Agent }), L"SecondaryCaption"));
        }
    }

    void MainWindow::FixUsage(std::wstring const& agent, std::wstring const& text, std::wstring const& folder) { BeginInAsync(folder, false, text, agent); }

    MenuFlyout MainWindow::Projects(std::function<void(std::wstring const& folder)> chosen)
    {
        MenuFlyout menu;
        // When it opens: there may be others by then.
        menu.Opening([this, chosen](IInspectable const& sender, auto&&)
        {
            auto items = sender.as<MenuFlyout>().Items();
            items.Clear();
            auto add = [&](std::wstring const& folder)
            {
                MenuFlyoutItem item;
                item.Text(::Agentur::Core::Chat::Visible(Strings::Project(folder)));
                item.Click([chosen, folder](auto&&, auto&&) { chosen(folder); });
                items.Append(item);
            };
            add(::Agentur::Core::Central::Folder());
            std::vector<std::pair<double, std::wstring>> folders;
            for (auto const& each : m_services->Projects)
            {
                if (each.Hidden || each.Gone || ::Agentur::Core::Central::Is(each.Folder)) continue;
                double used = 0;
                for (auto const& conversation : m_services->Conversations)
                {
                    auto project = conversation.Find(L"project"), when = conversation.Find(L"used");
                    if (project && when && project->AsNumber() == static_cast<double>(each.Id) && !TextOf(conversation, L"title").empty()) used = (std::max)(used, when->AsNumber().value_or(0));
                }
                folders.emplace_back(used, each.Folder);
            }
            if (folders.empty()) return;
            items.Append(MenuFlyoutSeparator());
            std::stable_sort(folders.begin(), folders.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
            for (auto const& [used, folder] : folders) add(folder);
        });
        return menu;
    }

    void MainWindow::ProbePlan(std::wstring const& what)
    {
        auto id = what.substr(0, what.find(L','));
        auto meter = m_plans.find(id);
        if (meter == m_plans.end()) return ::Agentur::Trace::Log(L"probe: no plan");
        auto& its = meter->second;
        if (what.ends_with(L",fix"))
        {
            ::Agentur::Trace::Log(L"probe: plan fix");
            return FixUsage(id, its.Report.Day.Fix, ::Agentur::Core::Central::Folder());
        }
        if (m_page != Shown::Plans) ShowPlansPage();
        if (its.Week = what.ends_with(L",week"); its.Week) FillPlan(id);
        // Not whose it is: the log is not the place for it.
        size_t texts = 0;
        std::function<void(DependencyObject const&)> count = [&](DependencyObject const& of)
        {
            if (of.try_as<TextBlock>()) ++texts;
            for (int i = 0; i < Media::VisualTreeHelper::GetChildrenCount(of); ++i) count(Media::VisualTreeHelper::GetChild(of, i));
        };
        count(its.Section);
        ::Agentur::Trace::Log(L"probe: plan " + id + L" asking " + std::to_wstring(its.Asking) + L" told " + std::to_wstring(its.Report.Told) + L" account " + std::to_wstring(!its.Report.Email.empty()) +
            L" habits " + std::to_wstring((its.Week ? its.Report.Week : its.Report.Day).Habits.size()) + L" texts " + std::to_wstring(texts));
    }
}
