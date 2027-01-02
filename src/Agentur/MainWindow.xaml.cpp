#include "pch.h"
#include "MainWindow.xaml.h"
#include "Central.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif
#include <fstream>
#include <shobjidl.h>
#include "AppIcon.h"
#include "CommandLine.h"
#include "Icons.h"
#include "Link.h"
#include "Phone.h"
#include "Shortcut.h"
#include "Strings.h"
#include "Times.h"
#include "Ui/Arrangement.h"
#include "Trace.h"
#include "Native/Editor.h"
#include "Native/Shell.h"
#include "Native/TextScale.h"
#include <winrt/Microsoft.UI.Xaml.Documents.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>

using namespace winrt;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Ui = ::Agentur::Core::Ui;
using RowKind = Ui::Row::Kind;

namespace winrt::Agentur::implementation
{
    void MainWindow::InitializeComponent()
    {
        MainWindowT::InitializeComponent();
        ExtendsContentIntoTitleBar(true);
        // The caption buttons follow Windows by themselves, but not --theme.
        if (auto theme = ::Agentur::CommandLine::Value(L"--theme"))
            AppWindow().TitleBar().PreferredTheme(_wcsicmp(theme->c_str(), L"dark") == 0 ? TitleBarTheme::Dark : TitleBarTheme::Light);
        SetTitleBar(AppTitleBar());
        AppTitleBar().LayoutUpdated([this](auto&&, auto&&) { HoldBar(); });

        // The window owns its icon; Windows frees a shared one itself.
        auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 0, 0,
                                                  LR_DEFAULTSIZE | LR_SHARED));
        if (icon) AppWindow().SetIcon(Microsoft::UI::GetIconIdFromIcon(icon));

        AddPanel(0);
        VersionText().Text(Strings::Format(L"Version", { ::Agentur::Native::Shell::Version() }));
        ShowPage(Shown::Chat);

        NavigationViewItem add;
        add.Content(box_value(Strings::Get(L"NewConversation")));
        add.Icon(::Agentur::Icons::Get(L"new"));
        add.Tag(box_value(L"new"));
        // Each project has its own; this is for when they have no room.
        add.Visibility(Visibility::Collapsed);
        // Below, so that each icon stands where its row does; under the line.
        Nav().FooterMenuItems().InsertAt(1, add);
        m_newItem = add;
        NavTokensText().Text(Strings::Get(L"TokenUse"));
        NavTokensIcon().Child(::Agentur::Icons::Get(L"tokens"));
        Automation::AutomationProperties::SetName(NavTokens(), Strings::Get(L"TokenUse"));
        Nav().Loaded([this, heard = false](auto&&, auto&&) mutable { if (!std::exchange(heard, true)) HearLine(); });
        NavAllText().Text(Strings::Get(L"AllProjects"));
        NavAllIcon().Child(::Agentur::Icons::Get(L"chat"));
        auto inAll = Strings::Format(L"NewIn", { Strings::Get(L"AllProjects") });
        ToolTipService::SetToolTip(NavAllNew(), box_value(inAll));
        Automation::AutomationProperties::SetName(NavAllNew(), inAll);
        NavTodoText().Text(Strings::Get(L"Tasks"));
        NavTodoIcon().Child(::Agentur::Icons::Get(L"todo"));
        Automation::AutomationProperties::SetName(NavTodo(), Strings::Get(L"Tasks"));
        HearDragging();
        NavAdd().Icon(::Agentur::Icons::Get(L"addproject"));
        PermissionLink().Content(box_value(Strings::Get(L"PermissionHistory")));
        TokensLink().Content(box_value(Strings::Get(L"TokenUse")));
    }

    void MainWindow::HoldBar()
    {
        auto root = AppTitleBar().XamlRoot();
        if (!root || !AppWindow()) return;
        std::vector<Windows::Graphics::RectInt32> taken;
        auto take = [&, scale = root.RasterizationScale()](FrameworkElement const& each)
        {
            if (each.Visibility() == Visibility::Collapsed || each.ActualWidth() <= 0 || each.ActualHeight() <= 0) return;
            auto at = each.TransformToVisual(nullptr).TransformBounds({ 0, 0, static_cast<float>(each.ActualWidth()), static_cast<float>(each.ActualHeight()) });
            auto pixels = [&](float value) { return static_cast<int32_t>(std::lround(value * scale)); };
            taken.push_back({ pixels(at.X), pixels(at.Y), pixels(at.Width), pixels(at.Height) });
        };
        auto buttons = [&](auto const& self, DependencyObject const& in) -> void
        {
            for (int i = 0; i < Media::VisualTreeHelper::GetChildrenCount(in); ++i)
            {
                auto child = Media::VisualTreeHelper::GetChild(in, i);
                // The box has buttons of its own, and is taken whole.
                if (child == SearchArea()) take(SearchArea());
                else if (auto button = child.try_as<Button>())
                {
                    if (button.IsEnabled()) take(button);
                }
                else if (auto element = child.try_as<UIElement>(); !element || element.Visibility() == Visibility::Visible) self(self, child);
            }
        };
        buttons(buttons, AppTitleBar());

        // Asked each time, since the control writes its own there too.
        auto bar = Microsoft::UI::Input::InputNonClientPointerSource::GetForWindowId(AppWindow().Id());
        auto had = bar.GetRegionRects(Microsoft::UI::Input::NonClientRegionKind::Passthrough);
        if (!std::equal(had.begin(), had.end(), taken.begin(), taken.end())) bar.SetRegionRects(Microsoft::UI::Input::NonClientRegionKind::Passthrough, taken);
    }

    void MainWindow::OnPaneToggle(TitleBar const&, IInspectable const&)
    {
        Nav().IsPaneOpen(!Nav().IsPaneOpen());
        // In a narrow window it only opens over the chat for a moment.
        if (!m_services || Nav().DisplayMode() != NavigationViewDisplayMode::Expanded) return;
        m_services->Settings.NavCollapsed = !Nav().IsPaneOpen();
        m_services->SaveSettings();
        PlacePaneSplitter();
    }

    void MainWindow::Arrange()
    {
        bool open = Nav().IsPaneOpen();
        bool collapsed = !open || Nav().DisplayMode() != NavigationViewDisplayMode::Expanded;
        SearchArea().Visibility(collapsed ? Visibility::Collapsed : Visibility::Visible);
        PlaceMeters();
        for (auto const& each : m_panels) each->SetCalm(collapsed);
        PlacePaneSplitter();
        PlaceChats();
        std::wstring title;
        if (m_page == Shown::Chat && m_panels.size() == 1 && !Panel()->Terminal.empty()) title = Panel()->Title();
        else if (auto status = m_page == Shown::Chat && m_panels.size() == 1 ? Status(Panel()->Id()) : nullptr)
        {
            title = TextOf(*status, L"title");
            auto state = Ui::MainModel::StateOf(*status);
            if (!title.empty() && (state == Ui::Showing::Waiting || state == Ui::Showing::Queued))
                title += L" \x00B7 " + Strings::Get(state == Ui::Showing::Waiting ? L"StateWaiting" : L"StateQueued");
            if (!title.empty() && !TextOf(*status, L"phone").empty()) title += L" \x00B7 " + Strings::Get(L"PhoneTag");
        }
        // The chat has no heading then.
        AppTitleBar().Subtitle(collapsed ? title : L"");
    }

    // ------------------------------------------------------ side by side

    com_ptr<ChatPanel> MainWindow::AddPanel(size_t at, std::wstring const& terminal)
    {
        auto panel = make_self<ChatPanel>();
        auto raw = panel.get();
        auto index = [this, raw] { return static_cast<size_t>(std::find_if(m_panels.begin(), m_panels.end(), [&](auto const& each) { return each.get() == raw; }) - m_panels.begin()); };
        panel->BeginIn = [this](std::wstring folder) { BeginInAsync(std::move(folder)); };
        panel->Limits = [this](long long project) { LimitAsync(project); };
        panel->SetUp = [this] { ShowSettings(); };
        panel->FindProgram = [this](std::wstring const& agent) { ChooseProgram(agent); };
        panel->Changes = [this, raw]
        {
            for (size_t i = 0; i < m_panels.size(); ++i)
                if (m_panels[i].get() == raw && i != m_active) Choose(i);
            ToggleChanges();
        };
        panel->Tokens = [this, raw] { DispatcherQueue().TryEnqueue([this, id = raw->Id()] { ShowTokens(id); }); };
        panel->Reach = [this, raw](bool on) { Reach(raw->Id(), on); };
        // Not from inside its own event.
        panel->Close = [this, index] { DispatcherQueue().TryEnqueue([this, index] { if (auto i = index(); i < m_panels.size()) ClosePanel(i); }); };
        panel->Key = [this](std::wstring const& key) { DoKey(key); };
        panel->GotFocus([this, index](auto&&, auto&&) { if (auto i = index(); i < m_panels.size() && i != m_active) Choose(i); });
        if (!terminal.empty())
        {
            auto shell = std::make_shared<ShellView>();
            shell->Id = panel->Terminal = terminal;
            shell->Panel = panel;
            shell->List = make_self<ListPage>();
            shell->List->Key = [this](std::wstring const& key) { DoKey(key); };
            HearShellPage(shell);
            HearShellBox(shell);
            panel->HoldShell(*shell->List);
            if (auto status = TerminalStatus(terminal)) shell->Open = IsSet(*status, L"open");
            m_boardShells.push_back(shell);
        }
        if (m_services) panel->Use(m_services);
        if (!terminal.empty()) ShowBoardShell(*m_boardShells.back());
        m_panels.insert(m_panels.begin() + static_cast<ptrdiff_t>(at), panel);
        Chats().Children().Append(*panel);
        return panel;
    }

    std::optional<size_t> MainWindow::PanelOf(std::wstring const& id) const
    {
        for (size_t i = 0; i < m_panels.size(); ++i)
            if (auto const& each = m_panels[i]; each->Terminal.empty() ? each->Id() == id : !id.empty() && (each->Terminal == id || each->Id() == id)) return i;
        return std::nullopt;
    }

    std::wstring MainWindow::NextTo(std::wstring const& id) const
    {
        // The rows as drawn before it went: its place in its project, not
        // among what is unread.
        auto fits = [&](Row const& row)
        {
            if (row.Is != RowKind::Conversation || row.Unread || row.Blank || row.Id == id || PanelOf(row.Id)) return false;
            auto status = Status(row.Id);
            return status && !IsSet(*status, L"hidden");
        };
        auto at = std::find_if(m_rows.begin(), m_rows.end(), [&](Row const& row) { return row.Is == RowKind::Conversation && !row.Unread && row.Id == id; });
        if (at == m_rows.end()) return {};
        if (auto below = std::find_if(at, m_rows.end(), fits); below != m_rows.end()) return below->Id;
        auto above = std::find_if(std::make_reverse_iterator(at), m_rows.rend(), fits);
        return above != m_rows.rend() ? above->Id : std::wstring{};
    }

    size_t MainWindow::SpotOf(size_t panel) const
    {
        auto last = m_panels.size() - 1, free = (std::min)(m_free, last);
        return panel == last ? free : panel < free ? panel : panel + 1;
    }

    size_t MainWindow::PanelOn(size_t spot) const
    {
        auto last = m_panels.size() - 1, free = (std::min)(m_free, last);
        return spot == free ? last : spot < free ? spot : spot - 1;
    }

    std::vector<com_ptr<ChatPanel>> MainWindow::OnBoard() const
    {
        std::vector board(m_panels.begin(), m_panels.end() - 1);
        board.insert(board.begin() + static_cast<ptrdiff_t>((std::min)(m_free, board.size())), m_panels.back());
        return board;
    }

    void MainWindow::PutOnBoard(std::vector<com_ptr<ChatPanel>> board, com_ptr<ChatPanel> const& free)
    {
        auto active = m_active < m_panels.size() ? m_panels[m_active] : nullptr;
        auto at = std::find(board.begin(), board.end(), free);
        m_free = static_cast<size_t>(at - board.begin());
        board.erase(at);
        board.push_back(free);
        m_panels = std::move(board);
        auto still = std::find(m_panels.begin(), m_panels.end(), active);
        m_active = still != m_panels.end() ? static_cast<size_t>(still - m_panels.begin()) : m_panels.size() - 1;
    }

    void MainWindow::PinToBoard(std::wstring const& id, std::optional<size_t> at)
    {
        if (!m_services || id.empty()) return;
        // At is a spot on the board as it will be.
        auto last = m_panels.size() - 1;
        auto from = PanelOf(id);
        auto terminal = TerminalStatus(id) ? id : std::wstring();
        auto free = m_panels.back();
        auto active = Panel();
        auto board = OnBoard();
        auto put = [&](com_ptr<ChatPanel> const& panel, size_t spot)
        {
            board.insert(board.begin() + static_cast<ptrdiff_t>((std::min)(spot, board.size())), panel);
        };
        if (m_page != Shown::Chat) ShowPage(Shown::Chat, id);
        if (from && *from < last)
        {
            auto panel = m_panels[*from];
            if (at)
            {
                board.erase(std::find(board.begin(), board.end(), panel));
                put(panel, *at);
                PutOnBoard(std::move(board), free);
            }
            m_active = *PanelOf(id);
        }
        else if (m_panels.size() == Ui::Arrangement::Most)
        {
            if (!at || PanelOn(*at) == last) return Open(id);
            // Never the same one in two chats.
            if (from)
            {
                SetFree({});
                m_panels.back()->Show(m_empty, {}, false);
            }
            auto there = PanelOn(*at);
            if (terminal.empty() && m_panels[there]->Terminal.empty()) m_panels[there]->Show(id);
            else
            {
                // One with a terminal is made for it, and goes with it.
                if (active == m_panels[there]) active = nullptr;
                m_active = 0;
                DropPanel(there);
                auto panel = AddPanel(there, terminal);
                if (terminal.empty()) panel->Show(id);
            }
            m_active = there;
        }
        else
        {
            // Without a spot, after the others, and before the free one if
            // that one is last.
            auto spot = at.value_or((std::min)(m_free, last) == last ? last : m_panels.size());
            if (from)
            {
                // It stays as it is, with what is written in it, pinned; a
                // new one where it was shows what is chosen on the left.
                auto now = std::find(board.begin(), board.end(), free) - board.begin();
                auto fresh = FreeChat();
                fresh->Show(m_empty, {}, false);
                board[static_cast<size_t>(now)] = fresh;
                put(free, spot);
                PutOnBoard(std::move(board), fresh);
            }
            else
            {
                auto panel = AddPanel(m_panels.size(), terminal);
                if (terminal.empty()) panel->Show(id);
                put(panel, spot);
                PutOnBoard(std::move(board), free);
            }
            m_active = *PanelOf(id);
        }
        // Dragged, the one that was in use stays so, and what is chosen on
        // the left with it; the free one, if that now has the dragged one.
        if (at)
        {
            auto still = std::find(m_panels.begin(), m_panels.end(), active);
            m_active = still != m_panels.end() && IdOn(*still) != id ? static_cast<size_t>(still - m_panels.begin()) : m_panels.size() - 1;
        }
        // The last one has nothing to show before there is an empty conversation.
        if (m_empty.empty() && m_panels.back()->Terminal.empty() && m_panels.back()->Id().empty()) m_services->Send(Link::Make(Link::Type::NewConversation));
        SaveBoard();
        ChatsChanged();
        Select();
        Arrange();
        DrawSoon();
        Panel()->FocusComposer();
        // A new one can take the focus only once it has been laid out.
        if (terminal.empty() || at) return;
        DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [strong = get_strong(), id]
        {
            auto there = strong->PanelOf(id);
            if (!there || strong->m_page != Shown::Chat) return;
            strong->Choose(*there);
            strong->Panel()->FocusComposer();
        });
    }

    void MainWindow::SaveBoard()
    {
        std::vector<std::wstring> board;
        for (size_t i = 0; i + 1 < m_panels.size(); ++i) board.push_back(IdOn(m_panels[i]));
        // Last: -1, so that it stays last.
        auto free = m_free < m_panels.size() - 1 ? static_cast<int>(m_free) : -1;
        if (m_services->Settings.Board == board && m_services->Settings.BoardFree == free) return;
        m_services->Settings.Board = std::move(board);
        m_services->Settings.BoardFree = free;
        m_services->SaveSettings();
    }

    void MainWindow::Choose(size_t index)
    {
        if (index >= m_panels.size() || m_page != Shown::Chat) return;
        m_active = index;
        ChatsChanged();
        Arrange();
        Select();
        DrawSoon();
    }

    void MainWindow::DropPanel(size_t index)
    {
        auto panel = m_panels[index];
        m_panels.erase(m_panels.begin() + static_cast<ptrdiff_t>(index));
        uint32_t at = 0;
        if (Chats().Children().IndexOf(*panel, at)) Chats().Children().RemoveAt(at);
        panel->Leave();
        auto shell = std::find_if(m_boardShells.begin(), m_boardShells.end(), [&](auto const& each) { return each->Panel == panel; });
        if (shell == m_boardShells.end()) return;
        Unwatch(**shell);
        if ((*shell)->ToProgram) (*shell)->ToProgram.Stop();
        (*shell)->List->Leave();
        m_boardShells.erase(shell);
    }

    void MainWindow::ClosePanel(size_t index)
    {
        if (index + 1 >= m_panels.size()) return;
        // The free one keeps its spot among those left.
        m_free = SpotOf(m_panels.size() - 1);
        if (SpotOf(index) < m_free) --m_free;
        DropPanel(index);
        if (m_active > index) --m_active;
        SaveBoard();
        if (m_page != Shown::Chat) return;
        Choose(m_active);
        Panel()->FocusComposer();
    }

    void MainWindow::ChatsChanged()
    {
        if (!m_services) return;
        TellLook();
        FollowChanges();
        // Those on the board come back by themselves.
        auto last = IdOn(m_panels.back());
        if (auto status = TerminalStatus(last) ? TerminalStatus(last) : Status(last); !status || TextOf(*status, L"title").empty()) last = m_services->Settings.LastShown;
        // The new one too: it has a row of its own while it is on show.
        m_model.Select(IdOn(Panel()));
        if (m_services->Settings.LastShown == last) return;
        m_services->Settings.LastShown = last;
        m_services->SaveSettings();
    }

    void MainWindow::TellLook()
    {
        if (!m_services || !m_services->Looks) return;
        std::vector<std::wstring> ids;
        for (auto const& each : m_panels)
            if (!each->Id().empty()) ids.push_back(each->Id());
        m_services->Looks(0, ids, m_front && m_page == Shown::Chat);
    }

    void MainWindow::Leave()
    {
        for (auto const& each : m_forget) each();
        m_forget.clear();
        m_minute.Stop();
        m_pcRounds.Stop();
        m_typed.Stop();
        m_seen = m_front = false;
        Watch();
        for (auto const& each : m_panels) each->Leave();
        if (m_aside) m_aside->Leave();
        for (auto const& each : m_boardShells)
        {
            if (each->ToProgram) each->ToProgram.Stop();
            each->List->Leave();
        }
        if (m_changes) m_changes->Leave();
        m_taskRounds.Stop();
        if (m_list) m_list->Leave();
    }

    void MainWindow::PlaceChats()
    {
        auto count = static_cast<int>(m_panels.size());
        // The tabs take some of the height, but only when there are any.
        auto width = ChatsPage().ActualWidth(), height = ChatsPage().ActualHeight();
        if (width <= 0) return;
        PlaceChanges();
        if (ChangesPlace().Visibility() == Visibility::Visible) width -= ChangesColumn().Width().Value;
        auto made = Ui::Arrangement::Of(count, static_cast<int>(SpotOf(m_active)), width, height);
        auto columns = Chats().ColumnDefinitions();
        auto rows = Chats().RowDefinitions();
        while (static_cast<int>(columns.Size()) > made.Columns) columns.RemoveAtEnd();
        while (static_cast<int>(rows.Size()) > made.Rows) rows.RemoveAtEnd();
        while (static_cast<int>(columns.Size()) < made.Columns) columns.Append(ColumnDefinition());
        while (static_cast<int>(rows.Size()) < made.Rows) rows.Append(RowDefinition());
        // Even again when there are more or fewer of them.
        if (m_columnShares.size() != static_cast<size_t>(made.Columns)) m_columnShares.assign(static_cast<size_t>(made.Columns), 1.0);
        if (m_rowShares.size() != static_cast<size_t>(made.Rows)) m_rowShares.assign(static_cast<size_t>(made.Rows), 1.0);
        for (uint32_t i = 0; i < columns.Size(); ++i) columns.GetAt(i).Width(GridLength{ m_columnShares[i], GridUnitType::Star });
        for (uint32_t i = 0; i < rows.Size(); ++i) rows.GetAt(i).Height(GridLength{ m_rowShares[i], GridUnitType::Star });
        PlaceChatSplitters(made);
        for (size_t i = 0; i < m_panels.size(); ++i)
        {
            auto spot = SpotOf(i);
            auto const& place = made.Places[spot];
            auto panel = m_panels[i];
            Agentur::ChatPanel element = *panel;
            Grid::SetRow(element, place.Row);
            Grid::SetColumn(element, place.Column);
            Grid::SetColumnSpan(element, place.Columns);
            element.Visibility(place.Shown ? Visibility::Visible : Visibility::Collapsed);
            panel->SetPlace(count > 1, i + 1 < m_panels.size(), i == m_active, !made.Tabs && place.Column > 0, !made.Tabs && place.Row > 0);
            Automation::AutomationProperties::SetName(element, count > 1 ? Strings::Format(L"ChatNumber", { std::to_wstring(spot + 1), std::to_wstring(count), panel->Title() }) : panel->Title());
        }

        Tabs().Visibility(made.Tabs ? Visibility::Visible : Visibility::Collapsed);
        if (!made.Tabs) return;
        bool was = std::exchange(m_syncing, true);
        auto items = Tabs().Items();
        while (items.Size() > m_panels.size()) items.RemoveAtEnd();
        while (items.Size() < m_panels.size()) items.Append(SelectorBarItem());
        for (uint32_t i = 0; i < items.Size(); ++i)
        {
            auto title = m_panels[PanelOn(i)]->Title();
            if (title.size() > 28) title = title.substr(0, 27) + L"\x2026";
            if (items.GetAt(i).Text() != title) items.GetAt(i).Text(title);
        }
        Tabs().SelectedItem(items.GetAt(static_cast<uint32_t>(SpotOf(m_active))));
        m_syncing = was;
    }

    void MainWindow::OnTabChanged(SelectorBar const&, SelectorBarSelectionChangedEventArgs const&)
    {
        uint32_t index = 0;
        if (m_syncing || !Tabs().Items().IndexOf(Tabs().SelectedItem(), index) || index >= m_panels.size()) return;
        Choose(PanelOn(index));
        Panel()->FocusComposer();
    }

    void MainWindow::OnKey(Input::KeyboardAccelerator const& sender, Input::KeyboardAcceleratorInvokedEventArgs const& e)
    {
        using Windows::System::VirtualKey;
        e.Handled(true);
        auto key = sender.Key();
        if (key == VirtualKey::W) DoKey(L"W");
        else if (key == VirtualKey::F6) DoKey(L"F6");
        else if (key == VirtualKey::G) DoKey(L"G");
        else DoKey(std::wstring(1, static_cast<wchar_t>(L'0' + static_cast<int>(key) - static_cast<int>(VirtualKey::Number0))));
    }

    void MainWindow::DoKey(std::wstring const& key)
    {
        if (key == L"N") NewHere();
        else if (key == L"F")
        {
            if (SearchArea().Visibility() == Visibility::Collapsed) OnPaneToggle(nullptr, nullptr);
            SearchBox().Focus(FocusState::Keyboard);
        }
        else if (key == L"G")
        {
            if (m_page == Shown::Chat) ToggleChanges();
        }
        else if (key == L"W") DispatcherQueue().TryEnqueue([this] { if (m_page == Shown::Chat) ClosePanel(m_active); });
        else if (key == L"F6")
        {
            // The left side, then each chat that can be seen, and round again.
            auto focused = Input::FocusManager::GetFocusedElement(Root().XamlRoot()).try_as<DependencyObject>();
            std::optional<size_t> in;
            for (; focused && !in; focused = Media::VisualTreeHelper::GetParent(focused))
                for (size_t i = 0; i < m_panels.size(); ++i)
                    if (focused == m_panels[i].as<DependencyObject>()) in = i;
            for (size_t i = in ? *in + 1 : 0; i < m_panels.size() && m_page == Shown::Chat; ++i)
                if (m_panels[i].as<UIElement>().Visibility() == Visibility::Visible) return m_panels[i]->FocusComposer();
            if (m_page == Shown::Todo) return (void)NavTodo().Focus(FocusState::Keyboard);
            if (NavAll().IsChecked().Value()) return (void)NavAll().Focus(FocusState::Keyboard);
            if (NavTokens().IsChecked().Value()) return (void)NavTokens().Focus(FocusState::Keyboard);
            auto item = Nav().SelectedItem().try_as<NavigationViewItem>();
            (item ? item : Nav().IsPaneOpen() ? NavAdd() : m_newItem).Focus(FocusState::Keyboard);
        }
        else if (auto spot = static_cast<size_t>(key[0] - L'1'); spot < m_panels.size() && m_page == Shown::Chat)
        {
            // In the order they stand on the board.
            Choose(PanelOn(spot));
            Panel()->FocusComposer();
        }
    }

    // --------------------------------------------- dragging what is left

    // By the pointer itself: the rows take it for their own clicks, and
    // Windows' dragging never hears of it then.
    void MainWindow::HearDragging()
    {
        auto hear = [this](RoutedEvent const& what, auto handler) { Nav().AddHandler(what, box_value(Input::PointerEventHandler([this, handler](auto&&, Input::PointerRoutedEventArgs const& e) { (this->*handler)(e); })), true); };
        hear(UIElement::PointerPressedEvent(), &MainWindow::OnPressed);
        hear(UIElement::PointerMovedEvent(), &MainWindow::OnDragged);
        hear(UIElement::PointerReleasedEvent(), &MainWindow::OnLetGo);
        Nav().PointerCaptureLost([this](auto&&, Input::PointerRoutedEventArgs const& e) { if (m_drag.On && e.OriginalSource() == Nav()) EndDrag(); });
        Root().PreviewKeyDown([this](auto&&, Input::KeyRoutedEventArgs const& e)
        {
            if (!m_drag.On || e.Key() != Windows::System::VirtualKey::Escape) return;
            e.Handled(true);
            EndDrag();
        });
    }

    void MainWindow::OnPressed(Input::PointerRoutedEventArgs const& e)
    {
        EndDrag();
        auto point = e.GetCurrentPoint(Nav());
        // A finger scrolls the list.
        if (point.PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Touch || !point.Properties().IsLeftButtonPressed() || !Nav().IsPaneOpen()) return;
        for (auto on = e.OriginalSource().try_as<DependencyObject>(); on && on != Nav(); on = Media::VisualTreeHelper::GetParent(on))
        {
            if (on.try_as<Button>()) return;
            auto item = on.try_as<NavigationViewItem>();
            if (!item) continue;
            std::wstring key(unbox_value_or<hstring>(item.Tag(), L""));
            auto drawn = m_drawn.find(key);
            if (drawn == m_drawn.end() || (drawn->second.Shows.Is != RowKind::Project && drawn->second.Shows.Is != RowKind::Conversation && drawn->second.Shows.Is != RowKind::Terminal) || drawn->second.Shows.Blank) return;
            m_drag.Key = key;
            m_drag.From = point.Position();
            return;
        }
    }

    void MainWindow::OnDragged(Input::PointerRoutedEventArgs const& e)
    {
        if (m_drag.Key.empty()) return;
        auto point = e.GetCurrentPoint(Nav());
        if (!point.Properties().IsLeftButtonPressed()) return EndDrag();
        DragTo(point.Position());
        if (m_drag.On && !m_drag.Held) m_drag.Held = Nav().CapturePointer(e.Pointer());
    }

    void MainWindow::DragTo(Windows::Foundation::Point const& at)
    {
        auto drawn = m_drawn.find(m_drag.Key);
        if (drawn == m_drawn.end()) return EndDrag();
        auto const& row = drawn->second.Shows;
        if (!m_drag.On)
        {
            if (std::hypot(at.X - m_drag.From.X, at.Y - m_drag.From.Y) < 8) return;
            if (row.Is != RowKind::Project && m_page != Shown::Chat) return;
            m_drag.On = true;
            drawn->second.Item.Opacity(.5);
            if (row.Is == RowKind::Project)
            {
                m_model.SetDragging(true);
                DrawSoon();
            }
        }
        if (row.Is != RowKind::Project)
        {
            DragOverBoard(row.Id, at);
            return;
        }

        // The favorites, each with what is under it, and where it goes among
        // the others, which stand by name.
        auto place = [this](FrameworkElement const& each)
        {
            double top = each.TransformToVisual(Nav()).TransformPoint({ 0, 0 }).Y;
            return std::pair{ top, top + each.ActualHeight() };
        };
        std::vector<Ui::MainModel::Block> blocks;
        auto [none, first] = place(NavLine());
        double end = first + 36, out = 0, last = first;
        bool above = true, found = false;
        for (auto const& each : m_rows)
        {
            if (each.Is == RowKind::MoreProjects) break;
            auto other = m_drawn.find(KeyOf(each));
            if (other == m_drawn.end()) continue;
            auto element = other->second.Line ? other->second.Line.as<FrameworkElement>() : other->second.Item.as<FrameworkElement>();
            if (!element.IsLoaded()) continue;
            auto [top, bottom] = place(element);
            // What is unread stays above them all.
            if (each.Unread)
            {
                first = last = (std::max)(first, bottom);
                end = first + 36;
                continue;
            }
            if (each.Is == RowKind::Place || each.Is == RowKind::Line) end = bottom;
            above = above && each.Is != RowKind::Line && each.Is != RowKind::Place && (each.Is != RowKind::Project || each.Favorite);
            if (above && each.Is == RowKind::Project) blocks.push_back({ std::stoll(each.Id), top, top });
            if (above && !blocks.empty()) blocks.back().Bottom = bottom;
            if (each.Is == RowKind::Project && !each.Favorite && !found && Ui::MainModel::Earlier(row.Title, each.Title))
            {
                out = top;
                found = true;
            }
            last = bottom;
        }
        auto lands = Ui::MainModel::Landing(blocks, first, end, at.Y, std::stoll(row.Id));
        if (lands && lands->Out) lands->Line = found ? out : last;
        m_drag.Lands = lands;
        DropLine().Visibility(lands && lands->Line >= first - 1 ? Visibility::Visible : Visibility::Collapsed);
        if (lands)
        {
            DropLine().Width((std::max)(0.0, Nav().OpenPaneLength() - 24));
            DropLine().Margin(Thickness{ 12, (std::max)(0.0, lands->Line - 1), 0, 0 });
        }
    }

    void MainWindow::DragOverBoard(std::wstring const& id, Windows::Foundation::Point const& at)
    {
        auto last = m_panels.size() - 1;
        auto from = PanelOf(id);
        bool pinned = from && *from < last, full = m_panels.size() == Ui::Arrangement::Most, adds = !pinned && !full;
        auto width = Chats().ActualWidth(), height = Chats().ActualHeight();
        auto count = static_cast<int>(m_panels.size() + (adds ? 1 : 0));
        // The spot on the board as it will be that the pointer is over, that
        // of the chat that shows what is chosen on the left too: there it is
        // pinned, and that one goes beside it.
        std::optional<size_t> over;
        auto to = Chats().TransformToVisual(Nav()).TransformPoint({ 0, 0 });
        double x = at.X - to.X, y = at.Y - to.Y;
        if (Chats().IsLoaded() && x >= 0 && y >= 0 && x < width && y < height)
        {
            auto made = Ui::Arrangement::Of(count, static_cast<int>(SpotOf(m_active)), width, height);
            if (made.Tabs) over = SpotOf(m_active);
            else
            {
                auto column = static_cast<int>(x * made.Columns / width), row = static_cast<int>(y * made.Rows / height);
                for (size_t i = 0; i < made.Places.size(); ++i)
                    if (auto const& each = made.Places[i]; row == each.Row && column >= each.Column && column < each.Column + each.Columns) over = i;
            }
        }
        m_drag.At.reset();
        // Not where it is already.
        if (over && !(pinned && *over == SpotOf(*from)) && !(full && from && PanelOn(*over) == last)) m_drag.At = over;
        // Where it would land is shown from the beginning, if there is a place free.
        bool shown = m_drag.At || adds;
        DropZone().Visibility(shown ? Visibility::Visible : Visibility::Collapsed);
        if (!shown) return;
        // As PinToBoard puts one without a spot.
        auto spot = m_drag.At.value_or((std::min)(m_free, last) == last ? last : m_panels.size());
        auto made = Ui::Arrangement::Of(count, static_cast<int>(spot), width, height);
        double left = 0, top = 0;
        if (!made.Tabs)
        {
            auto const& lands = made.Places[spot];
            width /= made.Columns;
            height /= made.Rows;
            left = width * lands.Column;
            top = height * lands.Row;
            width *= lands.Columns;
        }
        DropZone().Margin(Thickness{ left + 8, top + 8, 0, 0 });
        DropZone().Width((std::max)(0.0, width - 16));
        DropZone().Height((std::max)(0.0, height - 16));
        DropZone().Opacity(m_drag.At ? .94 : .5);
        DropText().Text(pinned ? Strings::Get(L"DropMove") : full ? Strings::Format(L"DropReplace", { m_panels[PanelOn(spot)]->Title() }) : Strings::Get(L"DropPin"));
    }

    void MainWindow::OnLetGo(Input::PointerRoutedEventArgs const&)
    {
        auto drag = m_drag;
        EndDrag();
        if (drag.On) Drop(drag);
    }

    void MainWindow::Drop(Dragging const& drag)
    {
        auto drawn = m_drawn.find(drag.Key);
        if (drawn == m_drawn.end()) return;
        auto const& row = drawn->second.Shows;
        if (row.Is != RowKind::Project && drag.At) PinToBoard(std::wstring(row.Id), drag.At);
        else if (row.Is == RowKind::Project && drag.Lands) SendOrder(drag.Lands->Out ? m_model.Without(std::stoll(row.Id)) : m_model.Moved(std::stoll(row.Id), drag.Lands->Before));
    }

    void MainWindow::ProbeDrag(std::wstring const& title, float x, float y, bool letGo)
    {
        // A project before a conversation about it.
        for (bool project : { true, false })
        for (auto const& each : m_rows)
            if ((each.Is == RowKind::Project) == project && each.Title.find(title) != std::wstring::npos)
            {
                EndDrag();
                m_drag.Key = KeyOf(each);
                DragTo({ x, y });
                if (!letGo) return;
                auto drag = m_drag;
                EndDrag();
                return Drop(drag);
            }
    }

    void MainWindow::EndDrag()
    {
        auto drag = std::exchange(m_drag, {});
        if (!drag.On) return;
        m_dragEnded = GetTickCount64();
        if (auto drawn = m_drawn.find(drag.Key); drawn != m_drawn.end()) drawn->second.Item.Opacity(1);
        m_model.SetDragging(false);
        DrawSoon();
        DropLine().Visibility(Visibility::Collapsed);
        DropZone().Visibility(Visibility::Collapsed);
        if (drag.Held) Nav().ReleasePointerCaptures();
    }

    void MainWindow::OnMostWorkingChanged(NumberBox const& sender, NumberBoxValueChangedEventArgs const&)
    {
        if (m_syncing || !m_services) return;
        // Emptied: as it was.
        if (std::isnan(sender.Value())) return sender.Value(m_services->Settings.MaxWorking);
        auto most = static_cast<int>(sender.Value());
        if (most == m_services->Settings.MaxWorking) return;
        m_services->Settings.MaxWorking = most;
        m_services->SaveSettings();
    }

    void MainWindow::OnTextSizeChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        if (m_syncing || !m_services || TextSizeBox().SelectedIndex() < 0) return;
        auto size = ::Agentur::Core::AppSettings::TextSizes[TextSizeBox().SelectedIndex()];
        if (size == m_services->Settings.TextSize) return;
        m_services->Settings.TextSize = size;
        ::Agentur::Native::TextScale::Choose(size);
        m_services->SaveSettings();
        // Seen at once, also in the quick window.
        m_services->SettingsChanged();
    }

    void MainWindow::OnThemeChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        auto at = ThemeBox().SelectedIndex();
        if (m_syncing || !m_services || at == m_themeShown) return;
        // Ctrl and a click takes the choice away, and there is always one.
        if (at < 0 || at >= static_cast<int>(m_themes.size()))
        {
            DispatcherQueue().TryEnqueue([weak = get_weak()] { if (auto self = weak.get(); self && self->ThemeBox().SelectedIndex() < 0) self->ThemeBox().SelectedIndex(self->m_themeShown); });
            return;
        }
        m_themeShown = at;
        m_services->Settings.Theme = m_themes[at].File;
        ::Agentur::Look::Choose(m_themes[at].File);
        m_services->SaveSettings();
        // Seen at once, also in the quick window.
        m_services->SettingsChanged();
    }

    fire_and_forget MainWindow::OnShowNotices(IInspectable const&, RoutedEventArgs const&)
    {
        auto strong = get_strong();
        // Put together by the build, beside the exe; shown here, not in
        // another program.
        auto path = ::Agentur::Native::Shell::ExecutablePath();
        path = path.substr(0, path.find_last_of(L'\\')) + L"\\licenses\\ThirdPartyNotices.txt";
        std::ifstream file(path, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (!file.is_open() || bytes.empty())
        {
            ::Agentur::Trace::Log(L"about: the notices cannot be read");
            co_return;
        }
        TextBox text;
        text.IsReadOnly(true);
        text.AcceptsReturn(true);
        text.TextWrapping(TextWrapping::Wrap);
        text.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
        text.FontSize(12);
        text.Height(480);
        ScrollViewer::SetVerticalScrollBarVisibility(text, ScrollBarVisibility::Auto);
        text.Text(::Agentur::Core::Json::FromUtf8(bytes));
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Resources().Insert(box_value(L"ContentDialogMaxWidth"), box_value(900.0));
        dialog.Title(box_value(Strings::Get(L"NoticesLink/Content")));
        dialog.Content(text);
        dialog.CloseButtonText(Strings::Get(L"Close"));
        dialog.DefaultButton(ContentDialogButton::Close);
        co_await dialog.ShowAsync();
    }

    void MainWindow::FillThemes()
    {
        // Looked for each time: the user may have been to get one, or have
        // changed what Windows has.
        auto themes = ::Agentur::Core::WindowsTheme::Installed();
        // Agentur's own come first of them, after what Windows has.
        auto owns = ::Agentur::Core::WindowsTheme::Owns();
        for (auto& each : owns) each.Name = Strings::Get(each.Own->Dark ? L"ThemeMidnight" : L"ThemeDaylight");
        themes.insert(themes.begin(), owns.begin(), owns.end());
        themes.insert(themes.begin(), ::Agentur::Look::OfWindows());
        themes.front().Name = Strings::Get(L"ThemeWindows");
        if (themes != m_themes)
        {
            m_themes = std::move(themes);
            ThemeBox().Items().Clear();
            for (auto const& each : m_themes)
            {
                GridViewItem item;
                item.Content(::Agentur::Look::Tile(each));
                Automation::AutomationProperties::SetName(item, each.Name);
                ToolTipService::SetToolTip(item, box_value(each.Name));
                ThemeBox().Items().Append(item);
            }
        }
        // One that is gone looks as Windows does.
        auto chosen = std::find_if(m_themes.begin(), m_themes.end(), [&](auto const& each) { return _wcsicmp(each.File.c_str(), m_services->Settings.Theme.c_str()) == 0; });
        m_themeShown = chosen == m_themes.end() ? 0 : static_cast<int>(chosen - m_themes.begin());
        ThemeBox().SelectedIndex(m_themeShown);
    }

    void MainWindow::ShowSize()
    {
        double size = ::Agentur::Native::TextScale::Chosen;
        if (m_size == size) return;
        bool first = std::exchange(m_size, size) == 0;
        // For what has no size of its own.
        Nav().FontSize(14 * size);
        // Titles are cut off early enough as it is. As dragged, at the text size there was then (MainWindow.Splitters.cpp).
        int dragged = m_services ? m_services->Settings.NavPaneWidth : 300;
        Nav().OpenPaneLength(dragged == 300 ? std::clamp(300 * size, 300.0, 480.0) : std::clamp(dragged * size, 200.0, 1000.0));
        PlacePaneSplitter();
        if (!first) ::Agentur::Native::TextScale::Refresh(Root());
    }

    void MainWindow::Use(::Agentur::Services* services)
    {
        m_services = services;
        ShowSize();
        m_dresser.Use(*this, Root());
        for (auto const& each : m_panels) each->Use(services);
        Nav().Loaded([this](auto&&, auto&&)
        {
            if (m_services->Settings.NavCollapsed) Nav().IsPaneOpen(false);
            // Not PaneOpened and PaneClosed: they come when the pane has
            // stopped moving, and the rest would change after it.
            Nav().RegisterPropertyChangedCallback(NavigationView::IsPaneOpenProperty(), [this](auto&&, auto&&) { Draw(); PlacePaneSplitter(); });
            Draw();
            // Ready to write: nothing can have the focus before this.
            if (m_page != Shown::Chat) return;
            Panel()->FocusComposer();
        });
        auto hear = [this](auto& event, auto handler) { m_forget.push_back([&event, token = event.Add(handler)] { event.Remove(token); }); };
        hear(m_services->ConversationChanged, [this](std::wstring const& id, bool show) { OnConversation(id, show); });
        hear(m_services->ProjectsChanged, [this]
        {
            DrawSoon();
            MarkBack(m_page == Shown::Chat ? PlaceOf(IdOn(Panel())) : m_place);
            if (m_page == Shown::Use) DrawUse();
        });
        hear(m_services->AgentsChanged, [this]
        {
            ShowPlans();
            if (m_page == Shown::Settings) FillAgents();
        });
        hear(m_services->UsageChanged, [this] { OnUse(); });
        hear(m_services->ReportArrived, [this](Value const& message) { OnReport(message); });
        hear(m_services->ServersArrived, [this](Value const& message) { OnServers(message); });
        hear(m_services->TerminalsChanged, [this](std::wstring const& opened)
        {
            DrawSoon();
            FollowBoardShells();
            // The one the user has just opened is on show.
            if (!opened.empty()) ShowTerminal(opened);
        });
        hear(m_services->TerminalAnswered, [this](Value const& message) { OnTerminalAnswer(message); });
        hear(m_services->TerminalOutputArrived, [this](Value const& message)
        {
            if (auto shell = ShellOf(TextOf(message, L"id")); shell && shell->List) shell->List->Output(message);
        });
        hear(m_services->SettingsChanged, [this]
        {
            ShowSize();
            m_dresser.Follow();
            if (m_page == Shown::Settings) FillSettings();
            if (m_changes) m_changes->ShowSize();
            if (m_list) m_list->ShowSize();
            for (auto const& each : m_boardShells) each->List->ShowSize();
        });
        Activated([this](auto&&, WindowActivatedEventArgs const& e)
        {
            m_front = e.WindowActivationState() != WindowActivationState::Deactivated;
            // The quick window may have written in the same one.
            for (auto const& each : m_panels) m_front ? each->TakeDraft() : each->KeepDraft();
            TellLook();
            if (!m_front) return;
            LookAtFolders(true);
            ReadTasksAsync();
            // Back from a terminal, where one was installed or signed in to.
            auto lacks = [](Value const& agent) { return TextOf(agent, L"state") != L"there" || (agent.Find(L"signedIn") && !::Agentur::Core::Json::IsSet(agent, L"signedIn")); };
            if (m_page == Shown::Settings || std::any_of(m_services->Agents.begin(), m_services->Agents.end(), lacks)) Ask(Link::Type::LookAtAgents);
        });
        VisibilityChanged([this](auto&&, WindowVisibilityChangedEventArgs const& e)
        {
            m_seen = e.Visible();
            Watch();
            // Not while nobody can see it.
            if (m_seen) m_pcRounds.Start();
            else m_pcRounds.Stop();
            if (m_seen) Ask(Link::Type::LookAtPlans);
        });
        HearGit();
        HearLists();
        hear(m_services->Found, [this](Value const& message) { ShowFound(message); });

        auto queue = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        HeatLabel().Text(Strings::Get(L"MeterHeat"));
        HeatStart().Content(box_value(Strings::Get(L"HeatStart")));
        MemoryLabel().Text(Strings::Get(L"MeterMemory"));
        DiskLabel().Text(Strings::Get(L"MeterDisk"));
        m_pcRounds = queue.CreateTimer();
        m_pcRounds.Interval(std::chrono::seconds(2));
        m_pcRounds.Tick([this](auto&&, auto&&) { MeasureAsync(); });
        m_pcRounds.Start();
        MeasureAsync();
        Root().SizeChanged([this](auto&&, auto&&) { PlaceMeters(); });
        ShowPlans();
        ReadTodoAsync();
        m_minute = queue.CreateTimer();
        m_minute.Interval(std::chrono::minutes(1));
        m_minute.Tick([this](auto&&, auto&&) { DrawSoon(); ShowPlans(); ReadTodoAsync(); if (m_seen) Ask(Link::Type::LookAtPlans); });
        Ask(Link::Type::LookAtPlans);
        m_minute.Start();
        m_typed = queue.CreateTimer();
        m_typed.Interval(std::chrono::milliseconds(200));
        m_typed.IsRepeating(false);
        m_typed.Tick([this](auto&&, auto&&)
        {
            Ask(Link::Type::Search, { { L"text", std::wstring(SearchBox().Text()) }, { L"number", ++m_searched } });
        });
    }

    void MainWindow::Begin()
    {
        for (auto const& each : m_services->Conversations)
        {
            if (auto terminal = TextOf(each, L"terminal"); !terminal.empty()) m_terminalChats[terminal] = TextOf(each, L"id");
            else if (TextOf(each, L"title").empty()) m_empty = TextOf(each, L"id");
        }
        // Not one in a project that is not on the left.
        auto listed = [&](Value const& status)
        {
            auto project = status.Find(L"project");
            return std::none_of(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Hidden && project && project->AsNumber() == static_cast<double>(each.Id); });
        };
        auto fits = [&](std::wstring const& id) { auto status = Status(id); return status && !IsSet(*status, L"hidden") && !TextOf(*status, L"title").empty() && listed(*status); };
        auto stays = [&](std::wstring const& id) { auto terminal = TerminalStatus(id); return terminal ? !IsSet(*terminal, L"hidden") && listed(*terminal) : fits(id); };
        auto last = m_services->Settings.LastShown;
        for (auto const& id : std::vector(m_services->Settings.Board))
            if (auto terminal = TerminalStatus(id); m_panels.size() < Ui::Arrangement::Most && stays(id) && !PanelOf(id))
            {
                auto at = m_panels.size() - 1;
                if (m_active == at) ++m_active;
                if (terminal) AddPanel(at, id);
                else AddPanel(at)->Show(id, {}, false);
            }
        m_free = m_services->Settings.BoardFree < 0 ? SIZE_MAX : static_cast<size_t>(m_services->Settings.BoardFree);
        // What the last chat had. It may have been pinned since.
        if (PanelOf(last)) last.clear();
        // Settings asked for from the tray stays, with the chat behind it.
        if (m_page != Shown::Chat)
        {
            if (stays(last) && TerminalStatus(last)) SetFree(last);
            else if (stays(last)) Panel()->Show(last);
        }
        else if (stays(last)) Open(last);
        else NewConversation();
        DrawSoon();
        ReadTasksAsync();
    }

    Value const* MainWindow::Status(std::wstring const& id) const
    {
        if (m_services && !id.empty())
            for (auto const& conversation : m_services->Conversations)
                if (TextOf(conversation, L"id") == id) return &conversation;
        return nullptr;
    }

    void MainWindow::Ask(wchar_t const* type, std::initializer_list<std::pair<wchar_t const*, Value>> with)
    {
        auto message = Link::Make(type);
        for (auto const& [name, value] : with) message.Set(name, value);
        m_services->Send(message);
    }

    void MainWindow::Open(std::wstring const& id, std::wstring const& at)
    {
        m_wantsNew = false;
        if (m_changes) m_changes->CloseFile();
        if (TerminalStatus(id)) return ShowTerminal(id);
        // A terminal's is only there.
        if (auto terminal = TerminalUnder(id); !terminal.empty()) return ShowTerminal(terminal);
        ShowPage(Shown::Chat, id);
        // One on the board is there already; others go to the last chat.
        if (!PanelOf(id)) SetFree({});
        m_active = PanelOf(id).value_or(m_panels.size() - 1);
        Panel()->Show(id, at);
        ChatsChanged();
        Select();
        DrawSoon();
        Arrange();
    }

    void MainWindow::OnConversation(std::wstring const& id, bool show)
    {
        auto status = Status(id);
        if (!status) return;
        // One that belongs to a terminal is under it, on its page; never the
        // empty chat, and not on the left: the terminal's row has its sign.
        if (auto terminal = TextOf(*status, L"terminal"); !terminal.empty())
        {
            m_terminalChatAsked.erase(terminal);
            if (IsSet(*status, L"lost"))
            {
                // Deleted: the terminal gets a new one when it is shown next.
                m_terminalChats.erase(terminal);
                if (auto shell = ShellOf(terminal); shell) ShowBoardShell(*shell);
                return DrawSoon();
            }
            m_terminalChats[terminal] = id;
            if (auto later = m_terminalSayLater.find(terminal); later != m_terminalSayLater.end())
            {
                Ask(Link::Type::Say, { { L"id", id }, { L"text", later->second }, { L"files", Value::MakeArray() } });
                m_terminalSayLater.erase(later);
            }
            if (auto shell = ShellOf(terminal)) ShowBoardShell(*shell);
            if (!TextOf(*status, L"title").empty()) DrawSoon();
            return;
        }
        if (TextOf(*status, L"title").empty())
        {
            m_empty = id;
            bool blank = m_page == Shown::Chat && PanelOf({});
            if (show || (m_page == Shown::Chat && m_wantsNew) || (blank && m_active + 1 == m_panels.size())) ShowEmpty();
            // Not away from the one on the board that the user is in.
            else if (blank) m_panels.back()->Show(m_empty, {}, false);
            return;
        }
        // Something has been said in it: now it has a place on the left.
        if (m_empty == id)
        {
            m_empty.clear();
            show = show || (m_page == Shown::Chat && Panel()->Id() == id);
            if (!show && PanelOf(id)) ChatsChanged();
        }
        if (show) Open(id);
        if (auto there = PanelOf(id); there && IsSet(*status, L"hidden"))
        {
            if (*there + 1 < m_panels.size()) ClosePanel(*there);
            // The one beside it on the left; a new one only when there is none.
            else if (m_page == Shown::Chat && m_active == *there)
            {
                if (auto next = NextTo(id); !next.empty()) Open(next);
                else NewConversation();
            }
            // Behind the page that is on show, or beside the one in use.
            else m_panels.back()->Show(m_empty, {}, false);
        }
        if (IsSet(*status, L"hidden")) MarkBack(m_page == Shown::Chat ? PlaceOf(IdOn(Panel())) : m_place);
        DrawSoon();
        if (PanelOf(id)) Arrange();
    }

    // --------------------------------------------------------- the left side

    void MainWindow::DrawSoon()
    {
        if (std::exchange(m_drawing, true)) return;
        Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low,
            [weak = get_weak()]
        {
            auto self = weak.get();
            if (!self) return;
            self->m_drawing = false;
            self->Draw();
        });
    }

    void MainWindow::Draw()
    {
        bool compact = !Nav().IsPaneOpen();
        // Not under "more" while it is on show.
        if (!m_panels.empty()) m_model.Select(IdOn(Panel()));
        m_model.SetConversations(m_services->Conversations);
        m_model.SetTerminals(m_services->Terminals);
        m_model.SetProjects(m_services->Projects);
        m_model.SetTakes(m_services->Takes);
        std::map<long long, int> files;
        std::map<long long, Ui::MainModel::Apart> apart;
        for (auto const& each : m_services->Projects)
            if (auto repository = m_services->Git->Of(each.Folder); repository && repository->Git)
            {
                files[each.Id] = repository->Now.Total;
                auto& one = apart[each.Id];
                one.Now.Ahead = repository->Now.Ahead;
                one.Now.Behind = repository->Now.Behind;
                one.Syncing = IsSyncing(each.Folder);
            }
        m_model.SetFiles(std::move(files));
        m_model.SetApart(std::move(apart));
        auto rows = m_model.Rows(::Agentur::Core::Time::Now(),
            [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }, Strings::Language());

        m_rows = rows;
        DrawConversations();

        // Only what differs is touched, so that the list stands still under
        // the pointer and the focus stays where it is.
        m_syncing = true;
        m_newItem.Visibility(compact ? Visibility::Visible : Visibility::Collapsed);
        std::vector<NavigationViewItemBase> wanted;
        std::set<std::wstring> keys;
        PlaceTodo(compact);
        DrawAll(compact);
        for (auto const& row : rows)
        {
            // There is no room for it beside the icons, and the line is enough.
            if (row.Is == RowKind::Heading && compact) continue;
            auto key = KeyOf(row);
            keys.insert(key);
            auto& drawn = m_drawn[key];
            if (row.Is == RowKind::Line || row.Is == RowKind::Heading)
            {
                if (!drawn.Line)
                {
                    if (row.Is == RowKind::Line) drawn.Line = NavigationViewItemSeparator();
                    else
                    {
                        drawn.Line = NavigationViewItemHeader();
                        drawn.Line.Content(box_value(row.Title));
                    }
                    drawn.Line.Tag(box_value(key));
                }
                wanted.push_back(drawn.Line);
                continue;
            }
            if (!drawn.Item)
            {
                drawn.Item = NavigationViewItem();
                drawn.Item.Tag(box_value(key));
                // A project and a terminal have a page of their own, and are marked while it is on show:
                // the list will not mark a row that does not select (Select).
                if (row.Is != RowKind::Conversation && row.Is != RowKind::Terminal && row.Is != RowKind::Project) drawn.Item.SelectsOnInvoked(false);
                if (row.Is == RowKind::Conversation || row.Is == RowKind::Project || row.Is == RowKind::Terminal)
                    drawn.Item.ContextRequested([this](UIElement const& sender, Input::ContextRequestedEventArgs const& e) { OpenMenu(sender.as<NavigationViewItem>(), e); });
                if (row.Is == RowKind::Conversation || row.Is == RowKind::Terminal)
                {
                    auto over = [this, key](bool on) { return box_value(Input::PointerEventHandler([this, key, on](auto&&, auto&&) { PointAt(key, on); })); };
                    drawn.Item.AddHandler(UIElement::PointerEnteredEvent(), over(true), true);
                    for (auto const& gone : { UIElement::PointerExitedEvent(), UIElement::PointerCanceledEvent(), UIElement::PointerCaptureLostEvent() }) drawn.Item.AddHandler(gone, over(false), true);
                }
                DrawRow(drawn, row, compact);
            }
            else if (!(drawn.Shows == row) || drawn.Compact != compact) DrawRow(drawn, row, compact);
            wanted.push_back(drawn.Item);
        }
        auto items = Nav().MenuItems();
        for (uint32_t i = items.Size(); i-- > 0;)
        {
            std::wstring key(unbox_value_or<hstring>(items.GetAt(i).as<FrameworkElement>().Tag(), L""));
            if (keys.contains(key)) continue;
            items.RemoveAt(i);
            m_drawn.erase(key);
        }
        for (uint32_t i = 0; i < wanted.size(); ++i)
        {
            if (i < items.Size() && items.GetAt(i) == wanted[i]) continue;
            uint32_t now = 0;
            if (items.IndexOf(wanted[i], now)) items.RemoveAt(now);
            items.InsertAt(i, wanted[i]);
        }
        m_syncing = false;
        Select();
        Arrange();
        LookAtFolders(false);
    }

    void MainWindow::Select()
    {
        MarkAll();
        if (m_page != Shown::Chat)
        {
            NavigationViewItem item{ nullptr };
            Row wanted;
            if (m_page == Shown::Settings) item = NavSettings();
            // A project's page, whichever tab; not the tokens of one conversation.
            else if (m_page == Shown::Tokens && m_tokensOf.empty() && m_tokensProject)
            {
                wanted.Is = RowKind::Project;
                wanted.Id = std::to_wstring(m_tokensProject);
            }
            if (!wanted.Id.empty())
            {
                auto drawn = m_drawn.find(KeyOf(wanted));
                wanted.Unread = true;
                if (auto unread = m_drawn.find(KeyOf(wanted)); unread != m_drawn.end() && (drawn == m_drawn.end() || m_model.Held() == wanted.Id)) drawn = unread;
                if (drawn != m_drawn.end()) item = drawn->second.Item;
            }
            m_syncing = true;
            if (Nav().SelectedItem() != item) Nav().SelectedItem(item);
            m_syncing = false;
            return;
        }
        Row wanted;
        wanted.Id = IdOn(Panel());
        if (!Panel()->Terminal.empty()) wanted.Is = RowKind::Terminal;
        auto drawn = m_drawn.find(KeyOf(wanted));
        // Where the user chose it, or the only place that it has.
        wanted.Unread = true;
        if (auto unread = m_drawn.find(KeyOf(wanted)); unread != m_drawn.end() && (drawn == m_drawn.end() || m_model.Held() == wanted.Id)) drawn = unread;
        // With nothing selected, the bar stays by the one before.
        auto item = drawn != m_drawn.end() ? drawn->second.Item : Panel()->Id().empty() || Panel()->Id() == m_empty ? (Nav().IsPaneOpen() ? nullptr : m_newItem) : nullptr;
        m_syncing = true;
        if (Nav().SelectedItem() != item) Nav().SelectedItem(item);
        m_syncing = false;
    }

    void MainWindow::DrawRow(Drawn& drawn, Row const& row, bool compact)
    {
        auto const& item = drawn.Item;
        auto style = [](wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Style>(); };
        auto text = [&](std::wstring const& words, wchar_t const* look)
        {
            TextBlock block;
            block.Text(words);
            block.TextTrimming(TextTrimming::CharacterEllipsis);
            block.TextWrapping(TextWrapping::NoWrap);
            if (look) block.Style(style(look));
            return block;
        };

        Grid line;
        line.ColumnSpacing(8);
        ColumnDefinition wide, narrow;
        wide.Width(GridLength{ 1, GridUnitType::Star });
        narrow.Width(GridLength{ 0, GridUnitType::Auto });
        line.ColumnDefinitions().Append(wide);
        line.ColumnDefinitions().Append(narrow);

        if (row.Is == RowKind::Conversation || row.Is == RowKind::Terminal)
        {
            // One line: its sign (below), the title, and when.
            auto title = text(row.Title, nullptr);
            title.VerticalAlignment(VerticalAlignment::Center);
            if (row.Bold || row.State == Ui::Showing::Waiting) title.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
            if (row.Unread && !compact)
            {
                StackPanel both;
                both.Margin(Thickness{ 0, 4, 0, 6 });
                both.Children().Append(title);
                both.Children().Append(text(row.From, L"RowSecond"));
                line.Children().Append(both);
            }
            else line.Children().Append(title);

            StackPanel end;
            end.Orientation(Orientation::Horizontal);
            end.Spacing(6);
            end.VerticalAlignment(VerticalAlignment::Center);
            for (auto const& each : row.Labels)
            {
                Border label;
                label.Style(style(L"RowLabel"));
                label.Child(text(each, L"RowSecond"));
                end.Children().Append(label);
            }
            if (row.Pinned)
            {
                FontIcon pin;
                pin.Glyph(L"\xE718");
                pin.FontSize(12);
                pin.Style(style(L"SecondaryIcon"));
                end.Children().Append(pin);
            }
            auto when = text(row.When, L"RowSecond");
            when.HorizontalAlignment(HorizontalAlignment::Right);
            when.VerticalAlignment(VerticalAlignment::Center);
            drawn.When = when;
            drawn.Cross = nullptr;
            // Among the unread it says that it is read. What waits for an answer stays until it has one.
            if (compact || row.Blank || (row.Unread && !row.Bold)) end.Children().Append(when);
            else
            {
                Button cross;
                cross.Style(style(L"SubtleButton"));
                cross.Width(24);
                cross.Height(24);
                // As far to the right as the time, and the row no higher.
                cross.Margin(Thickness{ 0, -4, -6, -4 });
                cross.HorizontalAlignment(HorizontalAlignment::Right);
                cross.IsTabStop(false);
                FontIcon sign;
                sign.Glyph(row.Unread ? L"\xE73E" : L"\xE711");
                sign.FontSize(10);
                cross.Content(sign);
                auto what = Strings::Get(row.Unread ? L"MarkRead" : L"MenuHide");
                ToolTipService::SetToolTip(cross, box_value(what));
                Automation::AutomationProperties::SetName(cross, what + L", " + row.Title);
                cross.Click([this, id = row.Id, unread = row.Unread](auto&&, auto&&) { unread ? Ask(Link::Type::Read, { { L"id", id } }) : Hide(id); });
                // Or the conversation would open too.
                cross.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); });
                drawn.Cross = cross;
                Grid last;
                last.MinWidth(18);
                last.Children().Append(when);
                last.Children().Append(cross);
                end.Children().Append(last);
                when.Opacity(drawn.Over ? 0 : 1);
                cross.Visibility(drawn.Over ? Visibility::Visible : Visibility::Collapsed);
            }
            Grid::SetColumn(end, 1);
            line.Children().Append(end);
        }
        else
        {
            auto title = text(row.Title, row.Is == RowKind::More || row.Is == RowKind::Place ? L"RowSecond" : nullptr);
            title.VerticalAlignment(VerticalAlignment::Center);
            line.Children().Append(title);
            if (row.Is != RowKind::More)
            {
                StackPanel end;
                end.Orientation(Orientation::Horizontal);
                end.Spacing(8);
                if (row.Waiting > 1) end.Children().Append(text(std::to_wstring(row.Waiting), L"RowSecondCalls"));
                if (row.Is == RowKind::Project && !compact && row.Shows != Ui::Sign::None) end.Children().Append(::Agentur::Icons::Of(row.Shows, true));
                if (!row.Files.empty())
                {
                    Button files;
                    files.Style(style(L"RowLabelButton"));
                    files.Content(text(row.Files, L"RowSecond"));
                    files.IsTabStop(false);
                    ToolTipService::SetToolTip(files, box_value(Strings::Get(L"FilesTip")));
                    Automation::AutomationProperties::SetName(files, Strings::Get(L"Changes") + L", " + row.Files);
                    files.Click([this, folder = row.Tip](auto&&, auto&&) { ToggleChanges(folder); });
                    files.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); });
                    end.Children().Append(files);
                }
                else if (!row.Sync.empty())
                {
                    Button sync;
                    sync.Style(style(L"RowLabelButton"));
                    sync.Content(text(row.Sync, L"RowSecond"));
                    sync.IsTabStop(false);
                    auto name = Strings::Get(L"ChoreSync");
                    ToolTipService::SetToolTip(sync, box_value(row.Syncing ? row.SyncSaid : Strings::Get(L"ChoreSyncTip") + L"\n" + row.SyncSaid));
                    Automation::AutomationProperties::SetName(sync, row.Syncing ? row.SyncSaid : name + L", " + row.SyncSaid);
                    sync.Click([this, folder = row.Tip](auto&&, auto&&) { SyncProject(folder); });
                    sync.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); });
                    end.Children().Append(sync);
                }
                if (!row.Takes.empty())
                {
                    Button takes;
                    takes.Style(style(L"RowLabelButton"));
                    takes.Content(text(row.Takes, L"RowSecond"));
                    ToolTipService::SetToolTip(takes, box_value(Strings::Get(L"ResourceUse")));
                    Automation::AutomationProperties::SetName(takes, Strings::Get(L"ResourceUse") + L", " + row.Takes);
                    takes.Click([this, id = row.Id](auto&&, auto&&) { ShowUse({}, id); });
                    takes.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); });
                    end.Children().Append(takes);
                }
                if (row.Is == RowKind::MoreProjects)
                {
                    FontIcon turn;
                    turn.Glyph(row.Open ? L"\xE70E" : L"\xE70D");
                    turn.FontSize(10);
                    turn.Style(style(L"SecondaryIcon"));
                    end.Children().Append(turn);
                }
                end.VerticalAlignment(VerticalAlignment::Center);
                if (row.Is == RowKind::Project && !row.Gone && !compact)
                {
                    Button plus;
                    plus.Style(style(L"SubtleButton"));
                    plus.Width(28);
                    plus.Height(28);
                    plus.Margin(Thickness{ 0, 0, -8, 0 });
                    // The arrow keys go from row to row; the row's menu and Ctrl+N do the same.
                    plus.IsTabStop(false);
                    FontIcon sign;
                    sign.Glyph(L"\xE710");
                    sign.FontSize(12);
                    plus.Content(sign);
                    auto name = Strings::Format(L"NewIn", { row.Title });
                    ToolTipService::SetToolTip(plus, box_value(name));
                    Automation::AutomationProperties::SetName(plus, name);
                    plus.Click([this, folder = row.Tip](auto&&, auto&&) { BeginNew(folder); });
                    // Or the row would open or close too.
                    plus.Tapped([](auto&&, Input::TappedRoutedEventArgs const& e) { e.Handled(true); });
                    end.Children().Append(plus);
                }
                Grid::SetColumn(end, 1);
                line.Children().Append(end);
            }
        }
        item.Content(line);
        line.Opacity(row.Gone ? 0.6 : 1);

        bool inside = !compact && (row.Is == RowKind::Conversation || row.Is == RowKind::More || row.Is == RowKind::Terminal);
        // The signs stand under the projects' folders, open or not, so that the
        // titles are in line and nothing moves when they are left out.
        if (row.Is == RowKind::More && compact)
        {
            FontIcon dots;
            dots.Glyph(L"\xE712");
            dots.Style(style(L"SecondaryIcon"));
            item.Icon(dots);
        }
        else if (!drawn.Shows.Id.size() || drawn.Shows.Shows != row.Shows || drawn.Compact != compact)
        {
            // A closed project speaks for its conversations when there is no room beside it.
            if (row.Is == RowKind::Terminal && row.Shows == Ui::Sign::None)
            {
                // Idle: what it is, since there is nothing to tell of how.
                FontIcon prompt;
                prompt.Glyph(L"\xE756");
                prompt.Style(style(L"SecondaryIcon"));
                item.Icon(prompt);
            }
            else if (row.Is == RowKind::More || row.Is == RowKind::Conversation || row.Is == RowKind::Terminal || (compact && row.Is == RowKind::Project && row.Shows != Ui::Sign::None))
                item.Icon(::Agentur::Icons::Of(row.Shows, !compact));
            else if (row.Is == RowKind::Place)
            {
                FontIcon star;
                star.Glyph(L"\xE734");
                star.Style(style(L"SecondaryIcon"));
                item.Icon(star);
            }
            else item.Icon(::Agentur::Icons::Get(row.Is == RowKind::Project ? L"folder" : L"projects"));
        }
        // Without the names: which project it is.
        InfoBadge badge{ nullptr };
        if (compact && row.Is == RowKind::Project && !row.Title.empty())
        {
            badge = InfoBadge();
            badge.Style(style(L"BadgeLetter"));
            auto letter = row.Title.substr(0, IS_HIGH_SURROGATE(row.Title[0]) ? 2 : 1);
            CharUpperBuffW(letter.data(), static_cast<DWORD>(letter.size()));
            FontIconSource sign;
            sign.FontFamily(Media::FontFamily(L"Segoe UI"));
            sign.FontWeight(Windows::UI::Text::FontWeights::Bold());
            sign.Glyph(letter);
            badge.IconSource(sign);
        }
        item.InfoBadge(badge);
        auto spoken = row.Spoken;
        if (row.Is == RowKind::Project) spoken += L", " + Strings::Get(row.Open ? L"SpokenOpen" : L"SpokenClosed");
        Automation::AutomationProperties::SetName(item, spoken);
        Automation::AutomationProperties::SetLevel(item, inside ? 2 : 1);
        drawn.Shows = row;
        drawn.Compact = compact;
        SetTip(KeyOf(row), drawn);
        if (row.Is == RowKind::MoreProjects || row.Is == RowKind::More) ToolTipService::SetToolTip(item, compact ? box_value(row.Title) : nullptr);
    }

    void MainWindow::PointAt(std::wstring const& key, bool on)
    {
        auto found = m_drawn.find(key);
        if (found == m_drawn.end() || std::exchange(found->second.Over, on) == on || !found->second.Cross) return;
        found->second.When.Opacity(on ? 0 : 1);
        found->second.Cross.Visibility(on ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::SendOrder(std::vector<long long> const& order)
    {
        auto projects = Value::MakeArray();
        for (auto id : order) projects.Append(static_cast<double>(id));
        Ask(Link::Type::OrderProjects, { { L"projects", projects } });
    }

    void MainWindow::OpenMenu(NavigationViewItem const& item, Input::ContextRequestedEventArgs const& e)
    {
        auto drawn = m_drawn.find(std::wstring(unbox_value_or<hstring>(item.Tag(), L"")));
        if (drawn == m_drawn.end()) return;
        e.Handled(true);
        auto row = drawn->second.Shows;
        // Nothing has been said in it: there is nothing to rename, pin or hide.
        if (row.Blank) return;
        MenuFlyout menu;
        auto add = [&](wchar_t const* text, std::function<void()> what, bool can = true)
        {
            MenuFlyoutItem each;
            each.Text(Strings::Get(text));
            each.IsEnabled(can);
            each.Click([what = std::move(what)](auto&&, auto&&) { what(); });
            menu.Items().Append(each);
        };
        if (row.Is == RowKind::Conversation)
        {
            bool idle = row.State == Ui::Showing::Idle || row.State == Ui::Showing::Failed;
            add(L"MenuRename", [this, row] { RenameAsync(row.Id, row.Title); });
            if (row.Bold) add(L"MarkRead", [this, row] { Ask(Link::Type::Read, { { L"id", row.Id } }); });
            add(row.Pinned ? L"MenuUnpin" : L"MenuPin", [this, row] { Ask(Link::Type::Pin, { { L"id", row.Id }, { L"on", !row.Pinned } }); });
            if (auto there = PanelOf(row.Id); there && *there + 1 < m_panels.size()) add(L"BoardOff", [this, row] { if (auto now = PanelOf(row.Id)) ClosePanel(*now); });
            else add(L"MenuBoard", [this, row] { PinToBoard(row.Id); }, m_panels.size() < Ui::Arrangement::Most);
            add(L"MenuTerminal", [this, row] { Ask(Link::Type::Terminal, { { L"id", row.Id } }); }, idle && !row.Gone);
            if (auto status = Status(row.Id); status && idle && !row.Gone)
                for (auto const& agent : ::Agentur::Core::Agents::All())
                {
                    if (agent.Id == ::Agentur::Core::Agents::Of(TextOf(*status, L"agent")).Id) continue;
                    if (std::none_of(m_services->Agents.begin(), m_services->Agents.end(), [&](auto const& each) { return TextOf(each, L"id") == agent.Id && TextOf(each, L"state") == L"there"; })) continue;
                    MenuFlyoutItem each;
                    each.Text(Strings::Format(L"ContinueWith", { agent.Short }));
                    each.Click([this, id = row.Id, with = agent.Id](auto&&, auto&&) { ContinueWith(id, with); });
                    menu.Items().Append(each);
                }
            if (auto status = Status(row.Id); status && !TextOf(*status, L"folder").empty()) add(L"Changes", [this, folder = TextOf(*status, L"folder")] { ToggleChanges(folder); });
            add(L"ResourceUse", [this, row] { ShowUse(row.Id); });
            add(L"TokenUse", [this, row] { ShowTokens(row.Id); });
            if (auto status = Status(row.Id); status && IsSet(*status, L"canPhone"))
            {
                menu.Items().Append(MenuFlyoutSeparator());
                bool on = !TextOf(*status, L"phone").empty(), refused = IsSet(*status, L"phoneRefused");
                ToggleMenuFlyoutItem phone;
                phone.Text(Strings::Get(refused ? L"PhoneRefused" : L"PhoneOn"));
                phone.IsChecked(on);
                phone.IsEnabled(on || (!refused && !row.Gone && !IsSet(*status, L"elsewhere")));
                phone.Click([this, id = row.Id, on](auto&&, auto&&) { Reach(id, !on); });
                menu.Items().Append(phone);
                if (auto url = TextOf(*status, L"phoneUrl"); !url.empty())
                {
                    add(L"PhoneOpen", [url] { ::Agentur::Native::Editor::OpenLink(url); });
                    add(L"PhoneCopy", [url]
                    {
                        Windows::ApplicationModel::DataTransfer::DataPackage package;
                        package.SetText(url);
                        Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(package);
                    });
                }
            }
            if (auto status = Status(row.Id); status && !TextOf(*status, L"worktree").empty())
            {
                menu.Items().Append(MenuFlyoutSeparator());
                auto folder = TextOf(*status, L"folder");
                if (::Agentur::Native::Editor::HasEditor()) add(L"MenuEditor", [folder] { ::Agentur::Native::Editor::EditFolder(folder); });
                add(L"CopyBranch", [branch = TextOf(*status, L"worktree")]
                {
                    Windows::ApplicationModel::DataTransfer::DataPackage package;
                    package.SetText(branch);
                    Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(package);
                });
                add(L"RemoveCopy", [this, row] { RemoveCopyAsync(row.Id); }, idle);
            }
            menu.Items().Append(MenuFlyoutSeparator());
            auto older = m_model.Older(row.Id);
            bool any = !older.empty();
            add(L"MenuHideOlder", [this, older = std::move(older)] { for (auto const& each : older) Hide(each); }, any);
            add(L"MenuHide", [this, row] { Hide(row.Id); });
        }
        else if (row.Is == RowKind::Terminal)
        {
            // As a conversation's, and its shell's own.
            auto status = TerminalStatus(row.Id);
            if (!status) return;
            auto project = status->Find(L"project");
            add(L"MenuRename", [this, row] { RenameAsync(row.Id, row.Title); });
            if (row.Bold) add(L"MarkRead", [this, row] { Ask(Link::Type::Read, { { L"id", row.Id } }); });
            add(row.Pinned ? L"MenuUnpin" : L"MenuPin", [this, row] { Ask(Link::Type::Pin, { { L"id", row.Id }, { L"on", !row.Pinned } }); });
            if (auto there = PanelOf(row.Id)) add(L"BoardOff", [this, row] { if (auto now = PanelOf(row.Id)) ClosePanel(*now); });
            else add(L"MenuBoard", [this, row] { PinToBoard(row.Id); }, m_panels.size() < Ui::Arrangement::Most);
            menu.Items().Append(MenuFlyoutSeparator());
            add(L"TerminalNew", [this, of = static_cast<long long>(project ? project->AsNumber().value_or(0) : 0)] { NewTerminal(of); }, !row.Gone);
            add(L"TerminalClose", [this, row] { CloseTerminal(row.Id); }, IsSet(*status, L"open"));
            menu.Items().Append(MenuFlyoutSeparator());
            auto older = m_model.Older(row.Id);
            bool any = !older.empty();
            add(L"MenuHideOlder", [this, older = std::move(older)] { for (auto const& each : older) Hide(each); }, any);
            add(L"MenuHide", [this, row] { Hide(row.Id); });
        }
        else
        {
            auto id = std::stoll(row.Id);
            auto folder = row.Tip;
            add(L"NewConversation", [this, folder] { BeginNew(folder); }, !row.Gone);
            add(L"TerminalNew", [this, id] { NewTerminal(id); }, !row.Gone);
            auto repository = m_services->Git->Of(folder);
            bool git = !row.Gone && repository && repository->Git;
            if (git) add(L"NewInCopy", [this, folder] { NewCopyAsync(folder); }, !repository->Now.Commit.empty());
            menu.Items().Append(MenuFlyoutSeparator());
            if (git) add(L"Changes", [this, folder] { ToggleChanges(folder); });
            add(L"MenuFolder", [folder] { ::Agentur::Native::Editor::OpenFolder(folder); }, !row.Gone);
            if (::Agentur::Native::Editor::HasEditor()) add(L"MenuEditor", [folder] { ::Agentur::Native::Editor::EditFolder(folder); }, !row.Gone);
            menu.Items().Append(MenuFlyoutSeparator());
            add(L"ResourceUse", [this, row] { ShowUse({}, row.Id); });
            add(L"TokenUse", [this, id] { ShowTokens({}, id); });
            add(L"MenuLimits", [this, id] { LimitAsync(id); });
            menu.Items().Append(MenuFlyoutSeparator());
            if (row.Favorite)
            {
                add(L"MenuUp", [this, id] { SendOrder(m_model.Nudged(id, -1)); });
                add(L"MenuDown", [this, id] { SendOrder(m_model.Nudged(id, 1)); });
                add(L"MenuNoFavorite", [this, id] { SendOrder(m_model.Without(id)); });
            }
            else add(L"MenuFavorite", [this, id] { SendOrder(m_model.Moved(id, 0)); });
            add(L"MenuRemoveProject", [this, row] { HideProjectAsync(row.Id, row.Title); });
        }
        Windows::Foundation::Point at{};
        Primitives::FlyoutShowOptions options;
        if (e.TryGetPosition(item, at)) options.Position(at);
        else options.Placement(Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
        menu.ShowAt(item, options);
    }

    void MainWindow::Reach(std::wstring const& id, bool on) { ::Agentur::Phone::SetAsync(*m_services, Root().XamlRoot(), Root().ActualTheme(), id, on); }

    fire_and_forget MainWindow::RenameAsync(std::wstring id, std::wstring title)
    {
        auto strong = get_strong();
        TextBox name;
        name.Text(title);
        name.SelectAll();
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        auto what = Strings::Get(TerminalStatus(id) ? L"MenuRename" : L"RenameTitle");
        dialog.Title(box_value(what));
        dialog.Content(name);
        dialog.PrimaryButtonText(Strings::Get(L"RenameYes"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        Automation::AutomationProperties::SetName(name, what);
        if (co_await dialog.ShowAsync() == ContentDialogResult::Primary)
            Ask(Link::Type::Rename, { { L"id", id }, { L"title", std::wstring(name.Text()) } });
    }

    fire_and_forget MainWindow::HideProjectAsync(std::wstring id, std::wstring title)
    {
        auto strong = get_strong();
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Format(L"HideTitle", { title })));
        dialog.Content(box_value(Strings::Get(L"HideProjectText")));
        dialog.PrimaryButtonText(Strings::Get(L"HideYes"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        if (co_await dialog.ShowAsync() == ContentDialogResult::Primary) Ask(Link::Type::HideProject, { { L"project", std::stod(id) } });
    }

    void MainWindow::Hide(std::wstring const& id, bool on) { Ask(Link::Type::Hide, { { L"id", id }, { L"on", on } }); }

    fire_and_forget MainWindow::DeleteAsync(std::wstring id)
    {
        bool terminal = TerminalStatus(id) != nullptr;
        auto status = terminal ? TerminalStatus(id) : Status(id);
        if (m_asking || !status) co_return;
        m_asking = true;
        auto strong = get_strong();
        TextBlock about;
        about.Text(Strings::Get(terminal ? L"DeleteTerminalText" : L"DeleteOneText"));
        about.TextWrapping(TextWrapping::Wrap);
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Format(L"DeleteOneTitle", { TextOf(*status, L"title") })));
        dialog.Content(about);
        dialog.PrimaryButtonText(Strings::Get(L"DeleteYes"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Close);
        auto chosen = co_await dialog.ShowAsync();
        m_asking = false;
        if (chosen == ContentDialogResult::Primary) Ask(Link::Type::Delete, { { L"id", id } });
    }

    // --------------------------------------------------------------- search

    void MainWindow::OnSearchAccelerator(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& e)
    {
        e.Handled(true);
        DoKey(L"F");
    }

    void MainWindow::OnSearchChanged(AutoSuggestBox const&, AutoSuggestBoxTextChangedEventArgs const& e)
    {
        if (e.Reason() == AutoSuggestionBoxTextChangeReason::SuggestionChosen || !m_services) return;
        // Once there is a pause: every letter would be a search.
        m_typed.Stop();
        m_typed.Start();
    }

    void MainWindow::ShowFound(Value const& message)
    {
        auto number = message.Find(L"number");
        if (!number || number->AsInt().value_or(0) != m_searched) return;
        auto statusOf = [&](std::wstring const& id) { auto terminal = TerminalStatus(id); return terminal ? terminal : Status(id); };
        auto projectOf = [&](std::wstring const& id) -> std::wstring
        {
            auto status = statusOf(id);
            auto project = status ? status->Find(L"project") : nullptr;
            for (auto const& each : m_services->Projects)
                if (project && static_cast<double>(each.Id) == project->AsNumber().value_or(0)) return Strings::Project(each.Folder);
            return {};
        };
        // By project, that of the best one first.
        std::vector<std::pair<std::wstring, std::vector<Value const*>>> groups;
        if (auto results = message.Find(L"results"))
            for (auto const& each : results->Items())
            {
                auto project = projectOf(TextOf(each, L"id"));
                auto group = std::find_if(groups.begin(), groups.end(), [&](auto const& g) { return g.first == project; });
                if (group == groups.end()) group = groups.insert(groups.end(), { project, {} });
                group->second.push_back(&each);
            }
        auto look = [](wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Style>(); };
        m_found.clear();
        auto list = single_threaded_vector<IInspectable>();
        for (auto const& [project, results] : groups)
            for (auto result : results)
            {
                auto id = TextOf(*result, L"id");
                auto status = statusOf(id);
                if (!status) continue;
                StackPanel row;
                row.Padding(Thickness{ 0, 6, 0, 6 });
                if (result == results.front())
                {
                    TextBlock heading;
                    heading.Text(project);
                    heading.Style(look(L"RowSecondCalls"));
                    heading.Margin(Thickness{ 0, 0, 0, 4 });
                    row.Children().Append(heading);
                }
                TextBlock title;
                title.Text(TextOf(*status, L"title"));
                title.TextTrimming(TextTrimming::CharacterEllipsis);
                row.Children().Append(title);
                auto text = TextOf(*result, L"text");
                TextBlock second;
                second.Style(look(L"RowSecond"));
                second.TextTrimming(TextTrimming::CharacterEllipsis);
                if (text.empty())
                {
                    auto used = status->Find(L"used");
                    second.Text(::Agentur::Core::Time::Ago(used ? used->AsNumber().value_or(0) : 0, ::Agentur::Core::Time::Now(),
                        [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }, Strings::Language()));
                }
                else
                {
                    std::replace_if(text.begin(), text.end(), [](wchar_t c) { return c == L'\n' || c == L'\r' || c == L'\t'; }, L' ');
                    // The signs of its Markdown say nothing here.
                    std::erase_if(text, [](wchar_t c) { return c == L'*' || c == L'`' || c == L'#'; });
                    // What was found stands between \x2 and \x3.
                    bool found = false;
                    for (size_t at = 0; at < text.size();)
                    {
                        auto end = (std::min)(text.find_first_of(L"\x2\x3", at), text.size());
                        if (end > at)
                        {
                            Documents::Run run;
                            run.Text(text.substr(at, end - at));
                            if (found) run.FontWeight(Windows::UI::Text::FontWeights::Bold());
                            second.Inlines().Append(run);
                        }
                        if (end < text.size()) found = text[end] == L'\x2';
                        at = end + 1;
                    }
                }
                row.Children().Append(second);
                row.Tag(box_value(static_cast<int32_t>(m_found.size())));
                Automation::AutomationProperties::SetName(row, project + L", " + std::wstring(title.Text()));
                m_found.emplace_back(id, TextOf(*result, L"place"));
                list.Append(row);
            }
        if (m_found.empty() && !std::wstring_view(SearchBox().Text()).empty())
        {
            TextBlock nothing;
            nothing.Text(Strings::Get(L"NothingFound"));
            nothing.Style(look(L"RowSecond"));
            list.Append(nothing);
        }
        SearchBox().ItemsSource(list);
        SearchBox().IsSuggestionListOpen(list.Size() > 0 && !SearchBox().Text().empty());
    }

    void MainWindow::OnSearchChosen(AutoSuggestBox const&, AutoSuggestBoxQuerySubmittedEventArgs const& e)
    {
        auto row = e.ChosenSuggestion().try_as<StackPanel>();
        // Enter takes the first one.
        size_t index = row ? static_cast<size_t>(unbox_value_or<int32_t>(row.Tag(), 0)) : 0;
        if (index >= m_found.size()) return;
        auto [id, place] = m_found[index];
        SearchBox().IsSuggestionListOpen(false);
        Open(id, place);
    }

    void MainWindow::OpenTitled(std::wstring const& title)
    {
        if (title == L"*settings") return ShowPage(Shown::Settings);
        if (title == L"*todo") return ShowTodo();
        if (title.starts_with(L"*use"))
        {
            // *use:<title> with the programs of a conversation.
            for (auto const& each : m_services->Conversations)
                if (title.size() > 5 && TextOf(each, L"title").find(title.substr(5)) != std::wstring::npos) return ShowUse(TextOf(each, L"id"));
            return ShowUse();
        }
        if (title.starts_with(L"*limits:") || title.starts_with(L"*tip:"))
        {
            auto name = title.substr(title.find(L':') + 1);
            for (auto const& each : m_rows)
                if (each.Title == name)
                {
                    auto tip = m_drawn[KeyOf(each)].Tip;
                    if (title[1] == L't' && tip.IsOpen()) ::Agentur::Trace::Log(L"probe: tip " + std::wstring(unbox_value_or<hstring>(tip.Content(), L"")));
                    else if (title[1] == L't') tip.IsOpen(true);
                    else LimitAsync(std::stoll(each.Id));
                    return;
                }
            return;
        }
        if (title.starts_with(L"*end:"))
        {
            for (auto const& each : m_services->Conversations)
                if (TextOf(each, L"title").find(title.substr(5)) != std::wstring::npos) EndAgentAsync(TextOf(each, L"id"));
            return;
        }
        for (auto const& each : m_services->Conversations)
            if (TextOf(each, L"title").find(title) != std::wstring::npos) return Open(TextOf(each, L"id"));
    }

    fire_and_forget MainWindow::SearchFor(std::wstring text)
    {
        auto strong = get_strong();
        winrt::apartment_context here;
        SearchBox().Text(text);
        Ask(Link::Type::Search, { { L"text", text }, { L"number", ++m_searched } });
        co_await winrt::resume_after(std::chrono::seconds(2));
        co_await here;
        SearchBox().IsSuggestionListOpen(false);
        if (!m_found.empty()) Open(m_found[0].first, m_found[0].second);
    }

    // ------------------------------------------------------------- settings

    std::vector<std::pair<ToggleSwitch, bool*>> MainWindow::Switches()
    {
        auto& settings = m_services->Settings;
        return { { CommandsSwitch(), &settings.ShowCommands }, { AwakeSwitch(), &settings.KeepAwake }, { HeatSwitch(), &settings.ShowHeat }, { UpdateSwitch(), &settings.UpdateAgents },
                 { NeedsYouSwitch(), &settings.NotifyNeedsYou }, { DoneSwitch(), &settings.NotifyDone } };
    }

    void MainWindow::OnSwitched(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (m_syncing || !m_services) return;
        for (auto const& [each, setting] : Switches())
            if (each == sender && *setting != each.IsOn())
            {
                *setting = each.IsOn();
                m_services->SaveSettings();
                // What is said already looks different too.
                if (each == CommandsSwitch())
                    for (auto const& panel : m_panels) panel->ShowAgain();
                if (each == HeatSwitch()) MeasureAsync();
            }
    }

    void MainWindow::FillSettings()
    {
        bool was = std::exchange(m_syncing, true);
        auto const& settings = m_services->Settings;
        for (auto const& [each, setting] : Switches()) each.IsOn(*setting);
        auto const& sizes = ::Agentur::Core::AppSettings::TextSizes;
        if (!TextSizeBox().Items().Size())
        {
            Windows::Globalization::NumberFormatting::PercentFormatter percent({ hstring(Strings::Language()) }, L"US");
            percent.FractionDigits(0);
            for (auto each : sizes) TextSizeBox().Items().Append(box_value(percent.Format(each / 100.0)));
        }
        TextSizeBox().SelectedIndex(static_cast<int>(std::find(std::begin(sizes), std::end(sizes), settings.TextSize) - std::begin(sizes)));
        FillThemes();
        MostWorking().Value(settings.MaxWorking);
        bool quick = !settings.QuickShortcut.empty();
        QuickClear().Visibility(quick ? Visibility::Visible : Visibility::Collapsed);
        auto clear = Strings::Get(L"WaitRemove");
        ToolTipService::SetToolTip(QuickClear(), box_value(clear));
        Automation::AutomationProperties::SetName(QuickClear(), clear + L", " + settings.QuickShortcut);
        QuickKeys().Text(settings.QuickShortcut);
        QuickTaken().Visibility(quick && m_services->ShortcutTaken ? Visibility::Visible : Visibility::Collapsed);
        FillAgents();
        m_syncing = was;
    }

    fire_and_forget MainWindow::ReadStartAsync()
    {
        auto strong = get_strong();
        bool on = co_await ::Agentur::Native::Shell::StartupEnabledAsync();
        bool was = std::exchange(m_syncing, true);
        StartSwitch().IsOn(on);
        m_syncing = was;
    }

    fire_and_forget MainWindow::OnStartSwitched(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_syncing) co_return;
        auto strong = get_strong();
        bool wanted = StartSwitch().IsOn();
        bool on = co_await ::Agentur::Native::Shell::SetStartupEnabledAsync(wanted);
        StartRefused().Visibility(wanted && !on ? Visibility::Visible : Visibility::Collapsed);
        bool was = std::exchange(m_syncing, true);
        StartSwitch().IsOn(on);
        m_syncing = was;
    }

    void MainWindow::SetShortcut(std::wstring const& keys)
    {
        if (!m_services || keys == m_services->Settings.QuickShortcut) return;
        m_services->Settings.QuickShortcut = keys;
        m_services->SaveSettings();
        FillSettings();
    }

    void MainWindow::OnQuickCleared(IInspectable const&, RoutedEventArgs const&)
    {
        // The button goes away with it.
        QuickKeys().Focus(FocusState::Programmatic);
        SetShortcut({});
    }

    void MainWindow::OnQuickKey(IInspectable const&, Input::KeyRoutedEventArgs const& e)
    {
        using Windows::System::VirtualKey;
        if (e.Key() == VirtualKey::Tab || e.Key() == VirtualKey::Escape || !m_services) return;
        e.Handled(true);
        auto held = [](int key) { return GetKeyState(key) < 0; };
        unsigned modifiers = (held(VK_CONTROL) ? MOD_CONTROL : 0) | (held(VK_MENU) ? MOD_ALT : 0) | (held(VK_SHIFT) ? MOD_SHIFT : 0) | (held(VK_LWIN) || held(VK_RWIN) ? MOD_WIN : 0);
        auto shortcut = ::Agentur::Core::Shortcut::Of(modifiers, static_cast<unsigned>(e.Key()));
        if (shortcut) SetShortcut(shortcut->Text());
        else if (!modifiers && (e.Key() == VirtualKey::Back || e.Key() == VirtualKey::Delete)) SetShortcut({});
    }

    void MainWindow::OnNewAccelerator(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& e)
    {
        e.Handled(true);
        NewHere();
    }

    void MainWindow::OnItemInvoked(NavigationView const&, NavigationViewItemInvokedEventArgs const& e)
    {
        auto item = e.InvokedItemContainer();
        if (!item) return;
        std::wstring key(unbox_value_or<hstring>(item.Tag(), L""));
        if (key == L"new") return NewHere();
        if (item == NavAdd())
        {
            AddProject();
            return;
        }
        // The other rows are not shown but done something with.
        auto drawn = m_drawn.find(key);
        if (drawn == m_drawn.end()) return;
        auto const& row = drawn->second.Shows;
        // Letting go of one is not a click.
        if (GetTickCount64() - m_dragEnded < 300)
        {
            // But the list marks the row, whatever is on show.
            if (row.Is == RowKind::Project) DispatcherQueue().TryEnqueue([strong = get_strong()] { strong->Select(); });
            return;
        }
        if (row.Is == RowKind::Project)
        {
            // Not while the list is in the middle of telling of the press.
            DispatcherQueue().TryEnqueue([strong = get_strong(), id = std::stoll(row.Id), open = row.Open] { strong->PressProject(id, open); });
            return;
        }
        else if (row.Is == RowKind::Terminal)
        {
            DispatcherQueue().TryEnqueue([strong = get_strong(), id = row.Id, unread = row.Unread, pins = GetKeyState(VK_CONTROL) < 0]
            {
                if (pins) return strong->PinToBoard(id);
                strong->m_model.Hold(unread ? id : std::wstring());
                strong->ShowTerminal(id);
            });
            return;
        }
        else if (row.Is == RowKind::More) m_model.ShowMore(row.Under);
        else if (row.Is == RowKind::MoreProjects) m_model.ToggleOldProjects();
        else return;
        DrawSoon();
    }

    void MainWindow::PressProject(long long id, bool open)
    {
        // First its page; the next press hides what is under it, or shows it again.
        bool here = m_page == Shown::Tokens && m_tokensOf.empty() && m_tokensProject == id;
        if (here || !open) Ask(Link::Type::CloseProject, { { L"project", static_cast<double>(id) }, { L"on", open } });
        if (!here) ShowTokens({}, id, true);
        DrawSoon();
    }

    std::wstring MainWindow::Here() const
    {
        if (!m_panels.empty() && !m_panels[m_active]->Terminal.empty()) return FolderOfTerminal(m_panels[m_active]->Terminal);
        auto status = m_panels.empty() ? nullptr : Status(m_panels[m_active]->Id());
        if (!status) return {};
        // A working copy is for what it was made for; another begins in the project.
        if (!TextOf(*status, L"worktree").empty())
            for (auto const& each : m_services->Projects)
                if (auto project = status->Find(L"project"); project && project->AsNumber().value_or(0) == static_cast<double>(each.Id)) return each.Folder;
        return TextOf(*status, L"folder");
    }

    void MainWindow::NewHere()
    {
        if (!m_services) return;
        ClearBox();
        NewConversation(Here());
    }

    void MainWindow::BeginNew(std::wstring const& folder)
    {
        ClearBox();
        m_wantsNew = true;
        BeginInAsync(folder);
    }

    void MainWindow::NewConversation(std::wstring const& folder)
    {
        if (!m_services) return;
        bool begun = !m_empty.empty();
        m_wantsNew = !begun;
        ShowEmpty();
        if (!folder.empty() && GetFileAttributesW(folder.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            BeginInAsync(folder);
            return;
        }
        // In the last folder, if there is one: the host knows.
        if (!begun) m_services->Send(Link::Make(Link::Type::NewConversation));
    }

    void MainWindow::ShowEmpty()
    {
        if (!m_empty.empty()) m_wantsNew = false;
        if (m_changes) m_changes->CloseFile();
        ShowPage(Shown::Chat, New);
        SetFree({});
        m_active = m_panels.size() - 1;
        Panel()->Show(m_empty);
        ChatsChanged();
        Select();
        Arrange();
        // Its row on the left.
        DrawSoon();
    }

    fire_and_forget MainWindow::BeginInAsync(std::wstring folder, bool keep, std::wstring text, std::wstring agent)
    {
        if (m_asking || !m_services) co_return;
        m_asking = true;
        auto strong = get_strong();

        com_ptr<IFileOpenDialog> dialog;
        if (folder.empty() && SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put()))))
        {
            FILEOPENDIALOGOPTIONS options{};
            dialog->GetOptions(&options);
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
            com_ptr<IShellItem> chosen;
            PWSTR path{};
            if (dialog->Show(Microsoft::UI::GetWindowFromWindowId(AppWindow().Id())) == S_OK && dialog->GetResult(chosen.put()) == S_OK &&
                chosen->GetDisplayName(SIGDN_FILESYSPATH, &path) == S_OK)
            {
                folder = path;
                CoTaskMemFree(path);
            }
        }

        if (!folder.empty() && !m_services->Settings.Trusts(folder))
        {
            ContentDialog trust;
            trust.XamlRoot(Root().XamlRoot());
            trust.RequestedTheme(Root().ActualTheme());
            trust.Title(box_value(Strings::Get(L"TrustTitle")));
            trust.Content(box_value(Strings::Format(L"TrustText", { folder, L"\n" })));
            trust.PrimaryButtonText(Strings::Get(L"TrustYes"));
            trust.CloseButtonText(Strings::Get(L"TrustNo"));
            trust.DefaultButton(ContentDialogButton::Close);
            if (co_await trust.ShowAsync() == ContentDialogResult::Primary)
            {
                auto message = Link::Make(Link::Type::TrustFolder);
                message.Set(L"folder", folder);
                m_services->Send(message);
            }
            else folder.clear();
        }
        m_asking = false;
        if (folder.empty())
        {
            if (!keep) Panel()->NoFolder();
            co_return;
        }
        if (!text.empty()) PutInBox(text);
        auto message = Link::Make(Link::Type::NewConversation);
        message.Set(L"folder", folder);
        message.Set(L"keep", keep);
        if (!agent.empty()) message.Set(L"agent", agent);
        m_services->Send(message);
    }

    void MainWindow::RestoreAndActivate()
    {
        // Activating alone does nothing to a minimised window.
        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
            if (presenter.State() == OverlappedPresenterState::Minimized) presenter.Restore();
        Activate();
    }

    void MainWindow::ShowSettings()
    {
        Nav().SelectedItem(NavSettings());
    }

    MainWindow::Place MainWindow::PlaceOf(std::wstring const& conversation) const
    {
        if (TerminalStatus(conversation)) return { Shown::Chat, conversation };
        if (auto terminal = TerminalUnder(conversation); !terminal.empty()) return { Shown::Chat, terminal };
        auto status = Status(conversation);
        return { Shown::Chat, status && TextOf(*status, L"title").empty() ? New : conversation };
    }

    void MainWindow::MarkBack(Place const& now)
    {
        m_visited.Keep([this](Place const& each)
        {
            if (each.Project && std::none_of(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& project) { return project.Id == each.Project && !project.Hidden; })) return false;
            if (each.Of.empty() || each.Of == New) return true;
            if (TerminalStatus(each.Of)) return true;
            auto status = Status(each.Of);
            return status && !IsSet(*status, L"hidden");
        }, now);
        AppTitleBar().IsBackButtonEnabled(!m_visited.Empty());
        HoldBar();
    }

    void MainWindow::GoBack()
    {
        auto to = m_visited.Back();
        m_returning = true;
        if (to)
        {
            switch (to->Page)
            {
            case Shown::Settings: return ShowSettings();
            case Shown::Use: return ShowUse();
            case Shown::Plans: return ShowPlansPage();
            case Shown::Todo: return ShowTodo();
            case Shown::Permissions: return ShowPermissions();
            case Shown::Tokens:
                ShowTokens(to->Of, to->Project, to->Tab != ProjectTab::Tokens);
                if (to->Tab != m_projectTab) ShowProjectTab(to->Tab);
                return;
            case Shown::Chat: break;
            }
            if (to->Of == New) return NewConversation();
            if (!to->Of.empty() && IdOn(Panel()) != to->Of) return Open(to->Of);
        }
        // The chats are as they were left.
        ShowPage(Shown::Chat);
        Select();
        DrawSoon();
    }

    void MainWindow::OnSelectionChanged(NavigationView const&, NavigationViewSelectionChangedEventArgs const& e)
    {
        if (m_syncing) return;
        auto item = e.SelectedItem().try_as<NavigationViewItem>();
        if (!item || item == m_newItem) return;
        if (item == NavSettings())
        {
            ShowPage(Shown::Settings);
            return;
        }
        auto drawn = m_drawn.find(std::wstring(unbox_value_or<hstring>(item.Tag(), L"")));
        if (drawn != m_drawn.end() && drawn->second.Shows.Is == RowKind::Conversation)
        {
            auto row = drawn->second.Shows;
            if (row.Blank) return ShowEmpty();
            if (GetKeyState(VK_CONTROL) < 0) return PinToBoard(row.Id);
            m_model.Hold(row.Unread ? row.Id : std::wstring());
            Open(row.Id);
        }
    }

    void MainWindow::ShowPage(Shown page, std::optional<std::wstring> const& chat)
    {
        auto chats = PlaceOf(IdOn(Panel()));
        // Another chat on the board may have been chosen since it was shown.
        auto from = m_page == Shown::Chat ? chats : m_place;
        m_page = page;
        m_place = page == Shown::Tokens ? Place{ page, m_tokensOf, m_tokensProject, m_projectTab } : page != Shown::Chat ? Place{ page } : !chat ? chats : *chat == New ? Place{ page, New } : PlaceOf(*chat);
        // The first conversation takes the place of none.
        bool first = page == Shown::Chat && from.Page == Shown::Chat && from.Of.empty();
        if (!std::exchange(m_returning, false) && !first) m_visited.Leave(from, m_place);
        if (m_services) MarkBack(m_place);
        auto when = [&](Shown which) { return page == which ? Visibility::Visible : Visibility::Collapsed; };
        ChatsPage().Visibility(when(Shown::Chat));
        SettingsPage().Visibility(when(Shown::Settings));
        NavTodo().IsChecked(page == Shown::Todo);
        NavTokens().IsChecked(page == Shown::Tokens && m_tokensOf.empty() && !m_tokensProject);
        MarkAll();
        UsePage().Visibility(when(Shown::Use));
        PlansPage().Visibility(when(Shown::Plans));
        PlaceList();
        Watch();
        if (page == Shown::Settings && m_services)
        {
            FillSettings();
            ReadStartAsync();
            Ask(Link::Type::LookAtAgents);
        }
        if (!m_services) return;
        Arrange();
        TellLook();
    }
}
