#pragma once

#include "MainWindow.g.h"
#include "Native/PcMeter.h"
#include "Usage/Trail.h"
#include "ChangesPanel.xaml.h"
#include "ChatPanel.xaml.h"
#include "ListPage.xaml.h"
#include "Look.h"
#include "Ui/Arrangement.h"
#include <optional>
#include "Services.h"
#include "Tasks/Backlog.h"
#include "Todo/TodoList.h"
#include "Chat/Permissions.h"
#include "Usage/Tokens.h"
#include "Ui/MainModel.h"
#include "Ui/Visited.h"
#include "Ui/UsageRows.h"

namespace winrt::Agentur::implementation
{
    /// The main window. It draws; what the left side shows, and why, is
    /// Core's MainModel (DESIGN.md section 8).
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow() = default;
        void InitializeComponent();

        void Use(::Agentur::Services* services);
        /// The conversations are here: shows the one last looked at, or an
        /// empty chat.
        void Begin();
        /// Shows a conversation, at a place that a search gave.
        void Open(std::wstring const& id, std::wstring const& at = {});
        /// The active chat.
        com_ptr<implementation::ChatPanel> Panel() const { return m_panels[m_active]; }
        std::vector<com_ptr<implementation::ChatPanel>> const& Panels() const { return m_panels; }
        /// Gives a conversation a chat of its own on the board, or moves it
        /// there. On a full board it takes the place of the one at that place.
        void PinToBoard(std::wstring const& id, std::optional<size_t> at = {});
        void Choose(size_t index);
        /// Takes it off the board. The last chat is not on it and stays.
        void ClosePanel(size_t index);
        /// It is closed; the process may go on.
        void Leave();
        void RestoreAndActivate();
        void ShowSettings();
        /// To the page before this one, and in the end to the chats.
        void GoBack();
        /// As the pointer does on a card of the resource use page.
        void PointAtMinute(size_t card, double ago);
        /// An empty chat, to write in.
        /// In the folder; without one, in the last used.
        void NewConversation(std::wstring const& folder = {});
        /// As the user asks for one: without what was put in the box for another.
        void NewHere();
        void BeginNew(std::wstring const& folder);
        /// The folder of the active chat.
        std::wstring Here() const;
        /// With no folder, the user is asked for one.
        void AddProject(std::wstring const& folder = {}) { BeginInAsync(folder, true); }

        /// With a conversation's programs, or a project's conversations.
        void ShowUse(std::wstring const& conversation = {}, std::wstring const& project = {});
        void ChangeLimits(long long project) { LimitAsync(project); }

        // Tasks and the permission history (MainWindow.Lists.cpp)
        void ShowPermissions();
        /// Of a conversation, of a project, or of all.
        /// With `conversations` the project's page opens on those.
        void ShowTokens(std::wstring const& id = {}, long long project = 0, bool conversations = false);
        /// The tabs of a project's page. Their order there is in ProjectTabs.
        enum class ProjectTab { Tasks, Tokens, Conversations, Settings };
        void ShowProjectTab(ProjectTab tab);
        /// A press on a project on the left, that is open or not.
        void PressProject(long long id, bool open);
        /// Over a conversation on the left: its cross is in the place of the time.
        /// key: of the row (KeyOf).
        void PointAt(std::wstring const& key, bool on);
        /// "All projects", above the list.
        void OnNavAll(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnNavAllNew(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnNavAllMenu(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);
        com_ptr<implementation::ListPage> List() const
        {
            // Or the terminal in use on the board.
            auto shell = m_list ? nullptr : ShellOf(m_panels[m_active]->Terminal);
            return shell ? shell->List : m_list;
        }
        /// A new conversation with another agent, begun with what this one
        /// was about.
        void ContinueWith(std::wstring const& id, std::wstring const& agent);

        // Git (MainWindow.Git.cpp)
        /// Beside the chat, or away again when it is there: of the project,
        /// or of the active chat when none is given.
        void ToggleChanges(std::wstring const& project = {});
        /// Has an agent sync the project, with Changes open to show what it
        /// says. While one does, only that.
        void SyncProject(std::wstring const& project);
        bool IsSyncing(std::wstring const& project) const;
        com_ptr<implementation::ChangesPanel> const& Changes() const { return m_changes; }
        /// Asks for a name, and has a working copy made with it.
        fire_and_forget NewCopyAsync(std::wstring project, std::wstring name = {});
        fire_and_forget RemoveCopyAsync(std::wstring id);

        /// For the probe (ChatProbe).
        com_ptr<ChatPanel> TerminalPanel() const { return m_panels[m_active]->Terminal.empty() ? nullptr : m_panels[m_active]; }
        void ProbeTerminal(std::wstring const& id) { ShowTerminal(id); }
        void OpenTitled(std::wstring const& title);
        fire_and_forget SearchFor(std::wstring text);

        void OnSelectionChanged(Microsoft::UI::Xaml::Controls::NavigationView const&,
                                Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const&);

        void OnItemInvoked(Microsoft::UI::Xaml::Controls::NavigationView const&,
                           Microsoft::UI::Xaml::Controls::NavigationViewItemInvokedEventArgs const&);
        void OnNewAccelerator(Microsoft::UI::Xaml::Input::KeyboardAccelerator const&,
                              Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& e);

        void OnSearchAccelerator(Microsoft::UI::Xaml::Input::KeyboardAccelerator const&,
                                 Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& e);
        void OnSearchChanged(Microsoft::UI::Xaml::Controls::AutoSuggestBox const&, Microsoft::UI::Xaml::Controls::AutoSuggestBoxTextChangedEventArgs const& e);
        void OnSearchChosen(Microsoft::UI::Xaml::Controls::AutoSuggestBox const&, Microsoft::UI::Xaml::Controls::AutoSuggestBoxQuerySubmittedEventArgs const& e);
        void OnMeters(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnPlans(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnPlansSize(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::SizeChangedEventArgs const&);
        void OnUseSize(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::SizeChangedEventArgs const&);
        void OnTodo(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnNavTokens(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void HearLine();
        void OnKey(Microsoft::UI::Xaml::Input::KeyboardAccelerator const& sender, Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& e);
        void OnChatsSized(IInspectable const&, Microsoft::UI::Xaml::SizeChangedEventArgs const&) { PlaceChats(); }
        // The lines that can be dragged (MainWindow.Splitters.cpp).
        void OnPaneSizing(Agentur::Splitter const&, double moved);
        void OnPaneSized(Agentur::Splitter const&, IInspectable const&);
        void OnPaneReset(Agentur::Splitter const&, IInspectable const&);
        void OnChangesSizing(Agentur::Splitter const&, double moved);
        void OnChangesSized(Agentur::Splitter const&, IInspectable const&);
        void OnChangesReset(Agentur::Splitter const&, IInspectable const&);
        void PlacePaneSplitter();
        void PlaceChatSplitters(::Agentur::Core::Ui::Arrangement const& made);
        void SizeChats(Agentur::Splitter const& splitter, double moved);
        void ShareChatsEvenly(Agentur::Splitter const& splitter, IInspectable const&);
        void OnTabChanged(Microsoft::UI::Xaml::Controls::SelectorBar const&, Microsoft::UI::Xaml::Controls::SelectorBarSelectionChangedEventArgs const&);
        void OnMostWorkingChanged(Microsoft::UI::Xaml::Controls::NumberBox const&, Microsoft::UI::Xaml::Controls::NumberBoxValueChangedEventArgs const&);
        void OnThemeChanged(IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
        void OnTextSizeChanged(IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
        fire_and_forget OnShowNotices(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnHeatStart(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnShowUse(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { ShowUse(); }
        void OnShowPermissions(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { ShowPermissions(); }
        void OnShowTokens(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { ShowTokens(); }
        void OnSwitched(IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const&);
        fire_and_forget OnDeleteStored(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        fire_and_forget OnStartSwitched(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnQuickCleared(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void SetShortcut(std::wstring const& keys);
        void OnQuickKey(IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);

        void OnBack(Microsoft::UI::Xaml::Controls::TitleBar const&, IInspectable const&) { GoBack(); }
        void OnPaneToggle(Microsoft::UI::Xaml::Controls::TitleBar const&, IInspectable const&);
        void OnPaneMoved(Microsoft::UI::Xaml::Controls::NavigationView const&, IInspectable const&) { Arrange(); }

        /// For the probe: as if the row was dragged there, and let go.
        void ProbeDrag(std::wstring const& title, float x, float y, bool letGo);

    private:
        /// Fits the window to the left side being open, or a row of icons.
        void Arrange();
        /// With a terminal in it, or for a conversation, which is then shown.
        com_ptr<implementation::ChatPanel> AddPanel(size_t at, std::wstring const& terminal = {});
        /// Its page and what it is told of are gone; the terminal itself goes on.
        void DropPanel(size_t index);
        /// What is chosen on the left while it is in use: a conversation, or a terminal.
        static std::wstring IdOn(com_ptr<implementation::ChatPanel> const& panel) { return panel->Terminal.empty() ? panel->Id() : panel->Terminal; }
        /// The chat that has this conversation or terminal; "" is the empty chat.
        std::optional<size_t> PanelOf(std::wstring const& id) const;
        /// The spot on the board of a chat, and the chat on a spot.
        size_t SpotOf(size_t panel) const;
        size_t PanelOn(size_t spot) const;
        /// The chats as they stand on the board; and back, with the one that
        /// shows what is chosen on the left among them.
        std::vector<com_ptr<implementation::ChatPanel>> OnBoard() const;
        void PutOnBoard(std::vector<com_ptr<implementation::ChatPanel>> board, com_ptr<implementation::ChatPanel> const& free);
        /// The conversation below this one on the left, or above it: where
        /// the chat goes when this one is hidden or deleted. "" when none.
        std::wstring NextTo(std::wstring const& id) const;
        /// Where they stand, for the room there is.
        void PlaceChats();
        /// Which conversations are on show changed: for the host, and for
        /// the next time.
        void ChatsChanged();
        void DoKey(std::wstring const& key);
        void TellLook();
        void Reach(std::wstring const& id, bool on);
        void FillSettings();
        void FillThemes();
        /// Those that have a tile. The first is what Windows has.
        std::vector<::Agentur::Core::WindowsTheme> m_themes;
        int m_themeShown{ -1 };
        ::Agentur::Look::Dresser m_dresser;
        void ShowSize();
        double m_size{ 0 };
        void FillAgents();
        void ChooseProgram(std::wstring const& id);
        fire_and_forget KeyAsync(std::wstring id);
        fire_and_forget ReadStartAsync();
        /// The settings that are only on or off, and their switches.
        std::vector<std::pair<Microsoft::UI::Xaml::Controls::ToggleSwitch, bool*>> Switches();
        /// Terminal: one of a project's terminals (DESIGN.md section 8, "Terminals").
        enum class Shown { Chat, Settings, Use, Plans, Permissions, Tokens, Todo };
        /// chat: the conversation about to be shown, if the page is the chats
        /// and it is not the one that is there.
        void ShowPage(Shown page, std::optional<std::wstring> const& chat = {});
        /// Shows the conversation nothing has been said in yet, if there is
        /// one, and otherwise the chat without a folder.
        void ShowEmpty();
        /// text: for the message box, once the user has agreed to the folder.
        fire_and_forget BeginInAsync(std::wstring folder, bool keep = false, std::wstring text = {}, std::wstring agent = {});
        void OnConversation(std::wstring const& id, bool show);

        using Row = ::Agentur::Core::Ui::Row;
        struct Drawn
        {
            /// A line or a heading has only Line.
            Microsoft::UI::Xaml::Controls::NavigationViewItem Item{ nullptr };
            Microsoft::UI::Xaml::Controls::NavigationViewItemBase Line{ nullptr };
            Row Shows;
            bool Compact{ false };
            /// Of a conversation, one in the place of the other.
            Microsoft::UI::Xaml::UIElement When{ nullptr }, Cross{ nullptr };
            bool Over{ false };
            /// Of a conversation or a project; says what it takes as well.
            Microsoft::UI::Xaml::Controls::ToolTip Tip{ nullptr };
        };
        /// One that is unread is in two places.
        static std::wstring KeyOf(Row const& row) { return std::to_wstring(static_cast<int>(row.Is)) + L":" + row.Id + (row.Unread ? L":unread" : L""); }
        /// A row held down, and from 8 pixels on dragged: a project to its
        /// place, a conversation to the right edge.
        struct Dragging
        {
            std::wstring Key;
            Windows::Foundation::Point From{};
            bool On{ false }, Held{ false };
            /// The place on the board it lands on.
            std::optional<size_t> At;
            /// Among the favorites, or out of them.
            std::optional<::Agentur::Core::Ui::MainModel::Lands> Lands;
        };
        void HearDragging();
        void OnPressed(Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnDragged(Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnLetGo(Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void DragTo(Windows::Foundation::Point const& at);
        void Drop(Dragging const& drag);
        void DragOverBoard(std::wstring const& id, Windows::Foundation::Point const& at);
        void SaveBoard();
        void EndDrag();
        /// The left side as the model has it now. Soon: once for all that
        /// changes at the same time.
        void DrawSoon();
        void Draw();
        void DrawRow(Drawn& drawn, Row const& row, bool compact);
        void Select();
        void OpenMenu(Microsoft::UI::Xaml::Controls::NavigationViewItem const& item, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const& e);
        fire_and_forget RenameAsync(std::wstring id, std::wstring title);
        fire_and_forget HideProjectAsync(std::wstring id, std::wstring title);
        /// It can be shown again from its project's page.
        void Hide(std::wstring const& id, bool on = true);
        fire_and_forget DeleteAsync(std::wstring id);
        void SendOrder(std::vector<long long> const& order);
        void Ask(wchar_t const* type, std::initializer_list<std::pair<wchar_t const*, ::Agentur::Core::Json::Value>> with = {});

        // Git (MainWindow.Git.cpp)
        void HearGit();
        void CloseChanges();
        /// The one beside follows the active chat.
        void FollowChanges();
        void PlaceChanges();
        /// Reads what is new in the folders that are on show.
        void LookAtFolders(bool active);
        void OnDid(std::wstring const& id);
        std::wstring FolderOf(std::wstring const& id) const;

        // Tasks and the permission history, and a project's page (MainWindow.Lists.cpp)
        void HearLists();
        /// Makes the page, or takes it away when neither is on show.
        void PlaceList();
        /// The tasks of the project whose page is on show, if it is on them.
        fire_and_forget ReadTasksAsync();
        /// The folder of the project whose page is on its tasks or its history, else empty.
        std::wstring ProjectOfTasks() const;
        ::Agentur::Core::Json::Value ProjectTabs() const;
        void DrawTasks();
        /// What is to be done in all projects, and how much of it presses.
        void ShowTodo();
        /// Its row above the projects, which has only the icon when compact.
        void PlaceTodo(bool compact);
        void DrawAll(bool compact);
        /// Whether it is what the window shows.
        void MarkAll();
        std::optional<Row> m_allDrawn;
        bool m_allCompact{ false };
        long long AllProjects() const;
        /// Then draws it, and counts.
        fire_and_forget ReadTodoAsync();
        void DrawTodo();
        void CountTodo();
        void DoTodo(std::wstring const& key);
        void DrawConversations();
        void DrawPermissions();
        void AskTokens();
        void DrawTokens();
        void DrawProjectSettings();
        void OnPermissions(::Agentur::Core::Json::Value const& message);
        ::Agentur::Core::Chat::Setting SettingOf(std::wstring const& id) const;
        /// In the box of the empty chat, after what is written there.
        void PutInBox(std::wstring const& text);
        /// Empties that box, files and all: a new conversation begins with nothing in it.
        void ClearBox();
        void TellBox();

        // What the agents take (MainWindow.Use.cpp)
        void DrawUse();
        void PlaceFigures(Microsoft::UI::Xaml::Controls::Grid const& line, std::array<Microsoft::UI::Xaml::Controls::TextBlock, 3> const& figures);
        /// As wide as they are with the lines beside them, or without.
        void WidenFigures(Microsoft::UI::Xaml::Controls::Grid const& line) const;

        // The last minute of it (MainWindow.Pc.cpp)
        struct TrailView
        {
            Microsoft::UI::Xaml::Controls::Grid Whole{ nullptr };
            Microsoft::UI::Xaml::Shapes::Path Line{ nullptr }, Fill{ nullptr };
        };
        static TrailView MakeTrail(double height);
        /// colour: 1 to 8, or 0 for what is no project's.
        static void DrawTrail(TrailView const& view, ::Agentur::Core::Usage::Trail const& trail, double now, double width, double top, int colour);
        /// The colour of a project, the same for as long as the window is
        /// open; 0 when there are more than colours.
        int ColourOf(std::wstring const& trail) const;
        /// What each project took when the pointer is there.
        void DrawReadout(size_t card, double ago, double at, double width, double now);
        void KeepTrails();
        void KeepPc(::Agentur::Native::PcMeter::Reading const& now);
        void DrawPc();
        void PlaceUse();
        /// CPU, memory and GPU of each that has a row, by Shares::Each.
        std::map<std::wstring, std::array<::Agentur::Core::Usage::Trail, 3>> m_trails;
        double m_sharesAt{ 0 }, m_pcAt{ 0 };
        /// CPU, memory, disk and GPU of the whole PC, and the CPU's
        /// temperature when the user wants it; the disk has no trail.
        struct PcCard
        {
            Microsoft::UI::Xaml::Controls::Border Whole{ nullptr };
            Microsoft::UI::Xaml::Controls::TextBlock Number{ nullptr }, Caption{ nullptr };
            Microsoft::UI::Xaml::Controls::Grid Bar{ nullptr };
            /// The whole PC, and over it a line for each project.
            TrailView Plot;
            std::map<std::wstring, Microsoft::UI::Xaml::Shapes::Path> Lines;
            Microsoft::UI::Xaml::Shapes::Rectangle Cross{ nullptr };
            Microsoft::UI::Xaml::Controls::Canvas Over{ nullptr };
            Microsoft::UI::Xaml::Controls::Border Readout{ nullptr };
            /// How many seconds back the pointer is; below 0 when it is away.
            double Ago{ -1 };
            std::wstring Told;
        };
        std::array<PcCard, 5> m_pcCards;
        Microsoft::UI::Xaml::Controls::HyperlinkButton m_heatStart{ nullptr };
        std::array<::Agentur::Core::Usage::Trail, 5> m_pcTrails;
        /// The highest that the processor may have, in degrees: the top of its graph.
        double m_heatTop{ 100 };
        ::Agentur::Native::PcMeter::Reading m_pcNow;
        std::map<std::wstring, int> m_colours;
        bool m_useWide{ true };
        /// Cards beside each other, and how much longer the rows' lines are
        /// than at the least.
        uint32_t m_useAcross{ 0 };
        bool m_useHeat{ false };
        double m_useMore{ 0 };
        /// The labels that the left side has.
        std::map<long long, std::wstring> m_takesDrawn;
        bool m_refusedDrawn{ false };

        /// The host measures all while the window can be seen, so that the
        /// last minute is there when somebody wants to know.
        void Watch();
        /// The rings in the title bar.
        winrt::fire_and_forget MeasureAsync();
        void PlaceMeters();
        /// Tells Windows where the title bar takes the mouse; all else of it
        /// moves the window. WinUI's control does so only when the bar changes
        /// its size, and then with where things were before they made room.
        void HoldBar();
        void ShowPlans();
        /// The ring of each agent's plan, in the title bar.
        struct PlanMeter
        {
            Microsoft::UI::Xaml::Controls::StackPanel Whole{ nullptr };
            Microsoft::UI::Xaml::Shapes::Path Ring{ nullptr };
            Microsoft::UI::Xaml::Controls::TextBlock Number{ nullptr }, Label{ nullptr };
            Microsoft::UI::Xaml::Controls::ToolTip Tip{ nullptr };
            /// On the page: the limits, whose plan it is and what they went to.
            Microsoft::UI::Xaml::Controls::StackPanel Section{ nullptr };
            std::wstring Told;
            ::Agentur::Core::Usage::PlanWords Words;
            ::Agentur::Core::Usage::Report Report;
            bool Asking{ false }, Week{ false };
        };
        void ShowPlansPage();
        void FillPlan(std::wstring const& agent);
    public:
        /// For the probe: opens the page of the plans, or presses what is on it, and logs how much is there.
        void ProbePlan(std::wstring const& what);
        /// what: empty shows the project's MCP servers, "state" logs how they
        /// are, "<0 or 1>,<name>" turns one off or on (ChatProbe.h).
        void ProbeServers(long long project, std::wstring const& what);
    private:
        void OnReport(::Agentur::Core::Json::Value const& message);
        /// A new conversation in the project on show, with this in its box.
        /// folder: the project that the user chose for it.
        void FixUsage(std::wstring const& agent, std::wstring const& text, std::wstring const& folder);
        /// Those to start a conversation in: all projects, and then each, the latest first.
        Microsoft::UI::Xaml::Controls::MenuFlyout Projects(std::function<void(std::wstring const& folder)> chosen);
        winrt::fire_and_forget StartHeatAsync();
        bool IsCentral(long long project) const;
        std::map<std::wstring, PlanMeter> m_plans;
        std::shared_ptr<::Agentur::Native::PcMeter> m_pc{ std::make_shared<::Agentur::Native::PcMeter>() };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_pcRounds{ nullptr };
        bool m_measuring{ false };
        void OnUse();
        void SetTip(std::wstring const& key, Drawn& drawn);
        fire_and_forget EndAgentAsync(std::wstring id);
        fire_and_forget LimitAsync(long long project);
        ::Agentur::Core::Json::Value LimitsOf(::Agentur::Core::Ui::Project const& project) const;
        void SetLimit(std::wstring const& what);
        /// The MCP servers each agent has in the project (DESIGN.md section 8,
        /// "MCP servers"), as last told, by project and agent.
        std::map<std::pair<long long, std::wstring>, ::Agentur::Core::Json::Value> m_servers;
        void OnServers(::Agentur::Core::Json::Value const& message);
        ::Agentur::Core::Json::Value ServersOf(long long project) const;
        /// "<agent> <0 or 1> <server>".
        void SwitchServer(std::wstring const& what);
        /// What a project's agents read (DESIGN.md section 5, "What the
        /// agents read"): its instruction files, the user's own words for it,
        /// and more folders. None for "All projects".
        ::Agentur::Core::Json::Value ReadsOf(::Agentur::Core::Ui::Project const& project) const;
        /// They go on the agent's command line, which Windows keeps short.
        static constexpr size_t MostInstructions = 8000, MostFolders = 20;
        /// "instructions <text>", "folders add", "folders remove <folder>",
        /// or "file <path>" to show one of the files.
        void SetReads(std::wstring const& what);
        fire_and_forget AddFolderAsync(long long project);

        // A project's terminals (MainWindow.Terminals.cpp)
        /// Its page, with the terminal in it.
        void ShowTerminal(std::wstring const& id);
        /// A terminal on the board, pinned or as what is chosen on the left.
        struct ShellView
        {
            std::wstring Id;
            /// The page that draws it, and the box and conversation under it.
            com_ptr<implementation::ListPage> List;
            com_ptr<ChatPanel> Panel;
            /// Its shell has run since it was shown: when it ends, it is left.
            bool Open{ false };
            /// The host sends what it writes.
            bool Watched{ false };
            /// The focus is to go to the box, or a command came from it.
            bool Focus{ false }, Ran{ false };
            /// The shell's own aliases and functions, in lower case.
            std::set<std::wstring> Names;
            /// The terminal and state the box was last told.
            std::pair<std::wstring, bool> Told;
            Microsoft::UI::Dispatching::DispatcherQueueTimer ToProgram{ nullptr };
        };
        std::vector<std::shared_ptr<ShellView>> m_boardShells;
        /// The one on show with this terminal, or none.
        std::shared_ptr<ShellView> ShellOf(std::wstring const& id) const;
        bool OnShow(ShellView const& shell);
        /// What its page and its box do; the page is in shell.List.
        void HearShellPage(std::shared_ptr<ShellView> const& shell);
        void HearShellBox(std::shared_ptr<ShellView> const& shell);
        void Unwatch(ShellView& shell);
        /// Its conversation, when there is one; asked for when there is not.
        bool ShellChat(ShellView const& shell, std::wstring& chat);
        /// All of those on the board, after a change in the host.
        void FollowBoardShells();
        /// The last one on the board, which shows what is chosen on the left,
        /// is for this terminal; empty: for a conversation.
        void SetFree(std::wstring const& terminal);
        /// One for a conversation, put last: that kept aside, or a new one.
        com_ptr<ChatPanel> FreeChat();
        /// The terminal that was chosen on the left is gone, closed or hidden.
        void LeaveFreeShell();
        void ShowBoardShell(ShellView& shell);
        void DrawTerminal(ShellView& shell);
        ::Agentur::Core::Json::Value const* TerminalStatus(std::wstring const& id) const;
        /// While something runs in one: another of its project that waits in the
        /// same folder, or empty; and whether one more may be opened.
        std::wstring TerminalBeside(::Agentur::Core::Json::Value const& status) const;
        bool TerminalFits(::Agentur::Core::Json::Value const& status) const;
        /// The open terminal that a conversation is under; empty for others.
        std::wstring TerminalUnder(std::wstring const& conversation) const;
        /// A shell in the project's folder, shown once the host has it.
        void NewTerminal(long long project);
        void CloseTerminal(std::wstring const& id);
        /// "Fix with AI" for its last command, which failed.
        void FixInTerminal(std::wstring const& id);
        /// What the user wrote in the box under the terminal (one line for
        /// both): a command goes to the shell, the rest to its conversation.
        void SayInTerminal(std::wstring const& id, std::wstring const& text);
        std::wstring FolderOfTerminal(std::wstring const& id) const;
        /// Each terminal's conversation, as the host made it for the terminal.
        std::map<std::wstring, std::wstring> m_terminalChats;
        std::set<std::wstring> m_terminalChatAsked;
        /// The box under the terminal stands for its shell's prompt: tells
        /// it how the shell is, and moves the focus to where one types.
        void TellShell(ShellView& shell);
        void OnTerminalAnswer(::Agentur::Core::Json::Value const& answer);
        bool ForShell(ShellView const& shell, std::wstring const& text);
        /// Which programs there are, as looked for.
        std::map<std::wstring, bool> m_programs;
        /// What is to be said in a terminal's conversation once there is one.
        std::map<std::wstring, std::wstring> m_terminalSayLater;

        void ShowFound(::Agentur::Core::Json::Value const& message);
        ::Agentur::Core::Json::Value const* Status(std::wstring const& id) const;

        /// Those pinned to the board, and last the one that shows what is
        /// chosen on the left.
        std::vector<com_ptr<implementation::ChatPanel>> m_panels;
        /// The chat for what is chosen on the left, while that is a terminal.
        com_ptr<implementation::ChatPanel> m_aside;
        size_t m_active{ 0 };
        /// Where the last one stands on the board; the pinned ones fill the
        /// other places in their order. Beyond them all: last.
        size_t m_free{ SIZE_MAX };
        /// What each column and row of chats has, as stars: even until a line between them is dragged.
        std::vector<double> m_columnShares, m_rowShares;
        /// Between the columns of chats, and between the two rows.
        std::vector<Agentur::Splitter> m_columnSplitters;
        Agentur::Splitter m_rowSplitter{ nullptr };
        /// What a line being moved began from: the width it moves, or the shares.
        std::optional<double> m_sizingFrom;
        std::vector<double> m_sharesFrom;

        ::Agentur::Core::Ui::MainModel m_model;
        std::map<std::wstring, Drawn> m_drawn;
        bool m_drawing{ false };
        bool m_syncing{ false };
        /// What the left side shows now, in order.
        std::vector<Row> m_rows;
        Dragging m_drag;
        ULONGLONG m_dragEnded{ 0 };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_minute{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_typed{ nullptr };
        int m_searched{ 0 };
        /// What was found, as id and place, in the order it is listed.
        std::vector<std::pair<std::wstring, std::wstring>> m_found;
        Microsoft::UI::Xaml::Controls::NavigationViewItem m_newItem{ nullptr };
        bool m_asking{ false };
        std::wstring m_agentsDrawn;
        std::wstring m_modelsFocus;
        /// Under an agent in Settings: what its new conversations start with.
        void AddModels(Microsoft::UI::Xaml::Controls::StackPanel const& where, ::Agentur::Core::Json::Value const& agent);
        /// What Commit and Sync in Changes run with: Claude Code's only.
        void AddChoreModel(Microsoft::UI::Xaml::Controls::StackPanel const& where, ::Agentur::Core::Json::Value const& agent);
        /// And what they ask about, new and taken up again.
        void AddModes(Microsoft::UI::Xaml::Controls::StackPanel const& where, ::Agentur::Core::Json::Value const& agent);
        /// One of those choices: values and names, what is chosen now, and what to do with another.
        Microsoft::UI::Xaml::Controls::ComboBox ChoiceBox(std::wstring const& id, wchar_t const* title, std::vector<std::pair<std::wstring, std::wstring>> choices,
                                                          std::wstring const& now, std::function<void(std::wstring const&)> choose);
        /// The conversation nothing has been said in yet: not on the left.
        std::wstring m_empty;
        /// New conversation was chosen, so no other is shown by itself.
        bool m_wantsNew{ false };
        Shown m_page{ Shown::Chat };
        /// A page, and what it is of. For the chats Of is the conversation in
        /// use, New for one nothing has been said in, and nothing before
        /// there is any.
        struct Place
        {
            Shown Page{ Shown::Chat };
            std::wstring Of;
            long long Project{ 0 };
            ProjectTab Tab{ ProjectTab::Tokens };
            bool Same(Place const& other) const { return Page == other.Page && Of == other.Of && Project == other.Project; }
        };
        static constexpr wchar_t New[] = L"new";
        Place PlaceOf(std::wstring const& conversation) const;
        /// After a move, or when a conversation or project went away.
        void MarkBack(Place const& now);
        /// The page on show, and what led to it.
        Place m_place;
        ::Agentur::Core::Ui::Visited<Place> m_visited;
        /// The next page is one gone back to.
        bool m_returning{ false };

        struct UseLine
        {
            ::Agentur::Core::Ui::UsageRow Shows;
            Microsoft::UI::Xaml::Controls::Grid Whole{ nullptr };
            Microsoft::UI::Xaml::Controls::Button Turns{ nullptr }, Stops{ nullptr };
            Microsoft::UI::Xaml::Controls::FontIcon Arrow{ nullptr };
            Microsoft::UI::Xaml::Controls::TextBlock Title{ nullptr };
            Microsoft::UI::Xaml::Controls::Grid Front{ nullptr }, Inside{ nullptr };
            /// The colour of its lines, for a project.
            Microsoft::UI::Xaml::Shapes::Ellipse Dot{ nullptr };
            Microsoft::UI::Xaml::Controls::ToolTip Tip{ nullptr };
            std::array<Microsoft::UI::Xaml::Controls::TextBlock, 3> Figures{ nullptr, nullptr, nullptr };
            /// Not for a program.
            std::array<TrailView, 3> Trails;
        };
        std::map<std::wstring, UseLine> m_useLines;
        std::set<std::wstring> m_useClosed, m_useOpen;
        /// The row whose tooltip is open.
        std::wstring m_tip;
        /// The project whose limits are being set, and where it says what it
        /// has now.
        long long m_limiting{ 0 };
        Microsoft::UI::Xaml::Controls::TextBlock m_limitNow{ nullptr };
        bool m_watching{ false }, m_seen{ true };
        bool m_front{ false };
        std::vector<std::function<void()>> m_forget;

        com_ptr<implementation::ListPage> m_list;
        struct Board
        {
            std::wstring Folder;
            ::Agentur::Core::Tasks::Board Is;
        };
        /// Of the project whose page is on show.
        std::optional<Board> m_board;
        bool m_boardKnown{ false };
        /// Of every project on the left whose folder is there.
        ::Agentur::Core::Todo::List m_todo;
        std::vector<std::wstring> m_todoUnread, m_todoBare;
        bool m_todoKnown{ false }, m_readingTodo{ false }, m_readTodoAgain{ false };
        /// Used by one reading at a time, in the background.
        std::shared_ptr<::Agentur::Core::Tasks::Reader> m_taskReader = std::make_shared<::Agentur::Core::Tasks::Reader>();
        bool m_readingTasks{ false }, m_readTasksAgain{ false };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_taskRounds{ nullptr };
        std::vector<::Agentur::Core::Chat::Answered> m_permissions;
        bool m_permissionsKnown{ false }, m_morePermissions{ false };
        ::Agentur::Core::Usage::TokenPage m_tokens;
        std::wstring m_tokensOf;
        long long m_tokensProject{ 0 };
        ProjectTab m_projectTab{ ProjectTab::Tokens };
        bool m_tokensKnown{ false };

        com_ptr<implementation::ChangesPanel> m_changes;
        /// It is of this project, and not of the active chat.
        std::wstring m_changesOf;
        /// A file is open in it, over the chats.
        bool m_changesCover{ false };
        /// What each conversation did last, and when it was last at work.
        struct Did { std::wstring What; bool Working{ false }; ULONGLONG At{ 0 }; };
        std::map<std::wstring, Did> m_did;
        /// Waits for the host's answer about a working copy.
        std::function<void(::Agentur::Core::Json::Value const&)> m_copyAnswered;

        ::Agentur::Services* m_services{};
    };
}

namespace winrt::Agentur::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
