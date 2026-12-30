#include "pch.h"
#include "MainWindow.xaml.h"
#include "Central.h"
#include "Instructions.h"
#include "Chat/Words.h"
#include "Icons.h"
#include "Link.h"
#include "FileView.h"
#include "Native/Editor.h"
#include "Strings.h"
#include "Tasks/View.h"
#include "Times.h"
#include "Todo/TodoView.h"
#include "Trace.h"
#include <shobjidl.h>

// The pages that are lists of lines which open (DESIGN.md section 8): a
// project's tasks and history, what the user has allowed and denied, and the tokens.

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Agents = ::Agentur::Core::Agents;
namespace Chat = ::Agentur::Core::Chat;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Tasks = ::Agentur::Core::Tasks;
namespace Todo = ::Agentur::Core::Todo;

namespace winrt::Agentur::implementation
{
    namespace
    {
        Chat::Say Say()
        {
            return [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); };
        }
    }

    void MainWindow::HearLists()
    {
        auto hear = [this](auto& event, auto handler) { m_forget.push_back([&event, token = event.Add(handler)] { event.Remove(token); }); };
        hear(m_services->ProjectsChanged, [this]
        {
            ReadTasksAsync();
            ReadTodoAsync();
            // Its limits.
            DrawProjectSettings();
        });
        hear(m_services->PermissionsArrived, [this](Value const& message) { OnPermissions(message); });
        hear(m_services->TokensArrived, [this](Value const& message)
        {
            auto project = message.Find(L"project");
            if (m_page != Shown::Tokens || TextOf(message, L"id") != m_tokensOf || !project || project->AsNumber().value_or(0) != m_tokensProject) return;
            m_tokens.All.clear();
            m_tokens.Names.clear();
            if (auto days = message.Find(L"days"))
                for (auto const& each : days->Items()) m_tokens.All.push_back(::Agentur::Core::Usage::Tokens::FromJson(each));
            if (auto names = message.Find(L"names"))
                for (auto const& [of, name] : names->Members()) m_tokens.Names[of] = name.AsString().value_or(L"");
            m_tokens.Counting = IsSet(message, L"counting");
            m_tokensKnown = true;
            DrawTokens();
        });
        hear(m_services->HandedOver, [this](Value const& message)
        {
            auto text = TextOf(message, L"text");
            // Its agent has not told yet what was said: it does when it is opened.
            if (text.empty()) return Open(TextOf(message, L"id"));
            BeginInAsync(TextOf(message, L"folder"), false, text, TextOf(message, L"agent"));
        });
        m_taskRounds = DispatcherQueue().CreateTimer();
        m_taskRounds.Interval(std::chrono::seconds(10));
        m_taskRounds.Tick([this](auto&&, auto&&) { if (m_seen) m_page == Shown::Todo ? (void)ReadTodoAsync() : ShowProjectTab(m_projectTab); });
    }

    void MainWindow::PlaceList()
    {
        bool shown = m_page == Shown::Permissions || m_page == Shown::Tokens || m_page == Shown::Todo || m_page == Shown::Terminal;
        ListPlace().Visibility(shown ? Visibility::Visible : Visibility::Collapsed);
        // A terminal's conversation, under it; nothing on the other pages.
        DockTerminalChat();
        // What a terminal writes is sent only while its page is on show.
        if (m_watchingTerminal && m_services)
        {
            m_watchingTerminal = false;
            Ask(Link::Type::WatchTerminal, { { L"id", L"" } });
        }
        // Its page takes memory of its own, and is soon made again.
        if (m_list)
        {
            ListPlace().Child(nullptr);
            m_list->Leave();
            m_list = nullptr;
        }
        if (m_taskRounds) m_page == Shown::Tokens || m_page == Shown::Todo ? m_taskRounds.Start() : m_taskRounds.Stop();
        if (!shown || !m_services) return;

        m_list = make_self<ListPage>();
        m_list->Key = [this](std::wstring const& key) { DoKey(key); };
        // What leads away from the page is done when the page is no longer in
        // the middle of saying so.
        auto later = [this](std::function<void()> what) { DispatcherQueue().TryEnqueue([strong = get_strong(), what = std::move(what)] { what(); }); };
        auto with = [this](std::wstring const& key, auto what)
        {
            if (!m_board) return;
            for (auto const& task : m_board->Is.Tasks)
                if (task.File == key) return what(*m_board, task);
        };
        auto openTask = [this, with](std::wstring const& key) { with(key, [&](auto const& board, auto const& task) { m_list->Tell(key, Tasks::Details(board.Is, task, Say())); }); };
        auto editTask = [this, with](std::wstring const& key)
        {
            with(key, [this](auto const& board, auto const& task)
            {
                // Only on the page it was clicked in.
                ::Agentur::FileView::Open(*m_services->Git, task.File, board.Folder, [weak = get_weak(), list = m_list](Value const& told)
                {
                    if (auto self = weak.get(); self && self->m_list == list) list->ShowFile(told);
                });
            });
        };
        auto beginTask = [this, with, later](std::wstring const& key)
        {
            if (!m_board) return;
            for (auto const& feature : m_board->Is.Milestones)
                if (feature.File == key)
                    return later([this, folder = m_board->Folder, text = Tasks::MessageForFeature(m_board->Is, feature, Say())] { BeginInAsync(folder, false, text); });
            with(key, [&](auto const& board, auto const& task)
            {
                later([this, folder = board.Folder, text = Tasks::MessageFor(task, Say())] { BeginInAsync(folder, false, text); });
            });
        };
        // The lines of the Todo page, which a project's page has on a tab.
        auto openTodo = [this](std::wstring const& key)
        {
            auto [number, project] = Todo::WhichOf(key);
            auto item = std::find_if(m_todo.Items.begin(), m_todo.Items.end(), [&, number = number, &project = project](auto const& each) { return each.Number == number && Todo::SameFolder(each.Project, project); });
            Todo::Item unread;
            unread.Title = Strings::Get(L"TodoUnread");
            m_list->Tell(key, Todo::Details(item == m_todo.Items.end() ? unread : *item));
        };
        m_boardKnown = false;
        if (m_page == Shown::Tokens)
        {
            // A project's page has its tasks too, on a tab of their own.
            m_list->Open = [this, openTask, openTodo, later](std::wstring const& key)
            {
                if (m_projectTab == ProjectTab::Todo) return openTodo(key);
                if (m_projectTab != ProjectTab::Conversations) return openTask(key);
                // What is opened is on the left again.
                if (auto status = Status(key); status && IsSet(*status, L"hidden")) Hide(key, false);
                later([this, key] { Open(key); });
            };
            m_list->Button = [this, beginTask, later](std::wstring const& key)
            {
                if (key.starts_with(L"tab ")) return ShowProjectTab(static_cast<ProjectTab>(_wtoi(key.substr(4).c_str())));
                if (m_projectTab == ProjectTab::Todo) return later([this, key] { DoTodo(key); });
                if (m_projectTab == ProjectTab::Conversations)
                {
                    auto id = key.substr(key.find(L' ') + 1);
                    if (key.starts_with(L"delete ")) DeleteAsync(id);
                    else Hide(id, key.starts_with(L"hide "));
                    return;
                }
                if (key == L"update tasks")
                {
                    if (auto folder = ProjectOfTasks(); !folder.empty()) later([this, folder] { BeginInAsync(folder, false, Strings::Get(L"TasksMessageUpdate")); });
                    return;
                }
                if (key.starts_with(L"limit ")) return SetLimit(key.substr(6));
                if (key.starts_with(L"server ")) return SwitchServer(key.substr(7));
                if (key.starts_with(L"instructions ") || key.starts_with(L"folders ") || key.starts_with(L"file ")) return SetReads(key);
                if (m_projectTab != ProjectTab::Tokens) return beginTask(key);
                m_tokens.Days = _wtoi(key.c_str());
                DrawTokens();
            };
            m_list->Link = [this, later, editTask](std::wstring const& key)
            {
                if (m_projectTab != ProjectTab::Tokens) return editTask(key);
                auto id = key.substr(key.find(L':') + 1);
                bool project = key.starts_with(L"project:");
                later([this, id, project] { project ? ShowTokens({}, _wtoi64(id.c_str())) : ShowTokens(id); });
            };
            m_tokensKnown = false;
            ShowProjectTab(m_projectTab);
        }
        else if (m_page == Shown::Terminal)
        {
            // Keys, and the size it is drawn at, for the console it runs in.
            m_list->Terminal = [this](std::wstring const& type, Value const& message)
            {
                auto number = [&](wchar_t const* name) { auto found = message.Find(name); return found ? found->AsNumber().value_or(0) : 0.0; };
                if (type == L"terminalInput") Ask(Link::Type::TerminalInput, { { L"id", m_terminal }, { L"data", TextOf(message, L"data") } });
                else Ask(Link::Type::TerminalSize, { { L"id", m_terminal }, { L"columns", number(L"columns") }, { L"rows", number(L"rows") } });
            };
            // "Fix with AI" under a command that failed.
            m_list->Button = [this](std::wstring const& key)
            {
                if (key.starts_with(L"fix ")) DispatcherQueue().TryEnqueue([this, id = m_terminal] { FixInTerminal(id); });
            };
            // All that it has kept, once the page can take it, and then what comes.
            m_list->Ready = [this]
            {
                m_watchingTerminal = true;
                Ask(Link::Type::WatchTerminal, { { L"id", m_terminal } });
            };
            DrawTerminal();
        }
        else if (m_page == Shown::Todo)
        {
            m_list->Open = [this, openTodo, later](std::wstring const& key)
            {
                if (key.starts_with(L"fill ")) return later([this, key] { DoTodo(key); });
                openTodo(key);
            };
            m_list->Button = [this, later](std::wstring const& key) { later([this, key] { DoTodo(key); }); };
            DrawTodo();
            ReadTodoAsync();
        }
        else
        {
            m_list->Open = [this](std::wstring const& key) { Ask(Link::Type::Permissions, { { L"number", static_cast<double>(_wtoi64(key.c_str())) } }); };
            m_list->Link = [this, later](std::wstring const& key)
            {
                for (auto const& each : m_permissions)
                    if (std::to_wstring(each.Number) == key) later([this, id = each.Conversation] { Open(id); });
            };
            m_permissionsKnown = false;
            DrawPermissions();
            Ask(Link::Type::Permissions);
        }
        ListPlace().Child(*m_list);
    }

    // ------------------------------------------------------------ the tasks

    fire_and_forget MainWindow::ReadTasksAsync()
    {
        if (!m_services || m_readingTasks)
        {
            m_readTasksAgain = m_readingTasks;
            co_return;
        }
        m_readingTasks = true;
        auto strong = get_strong();
        apartment_context ui;
        do
        {
            m_readTasksAgain = false;
            auto folder = ProjectOfTasks();
            if (folder.empty()) break;
            auto reader = m_taskReader;
            // Files, and some of them may be on a slow drive.
            co_await resume_background();
            auto board = reader->Read(folder);
            co_await ui;
            if (m_forget.empty()) co_return;
            if (folder == ProjectOfTasks())
            {
                m_board.reset();
                if (board) m_board = Board{ folder, std::move(*board) };
                m_boardKnown = true;
                DrawTasks();
            }
            // Another one was opened meanwhile.
            else m_readTasksAgain = true;
        } while (m_readTasksAgain);
        m_readingTasks = false;
    }

    // ------------------------------------------------- what is to be done

    void MainWindow::ShowTodo()
    {
        m_syncing = true;
        Nav().SelectedItem(nullptr);
        m_syncing = false;
        ShowPage(Shown::Todo);
    }

    void MainWindow::OnTodo(IInspectable const&, RoutedEventArgs const&)
    {
        ShowTodo();
        // Where the left side only lies over the page, it goes as for the other rows.
        if (Nav().DisplayMode() != Controls::NavigationViewDisplayMode::Expanded) Nav().IsPaneOpen(false);
    }

    void MainWindow::OnNavTokens(IInspectable const&, RoutedEventArgs const&)
    {
        ShowTokens();
        if (Nav().DisplayMode() != Controls::NavigationViewDisplayMode::Expanded) Nav().IsPaneOpen(false);
    }

    long long MainWindow::AllProjects() const
    {
        for (auto const& each : m_services->Projects)
            if (::Agentur::Core::Central::Is(each.Folder)) return each.Id;
        return 0;
    }

    void MainWindow::MarkAll()
    {
        if (!m_services) return;
        bool on = m_page == Shown::Tokens && m_tokensOf.empty() && IsCentral(m_tokensProject);
        if (m_page == Shown::Chat)
            if (auto status = Status(Panel()->Id()))
                if (auto project = status->Find(L"project")) on = IsCentral(static_cast<long long>(project->AsNumber().value_or(0)));
        NavAll().IsChecked(on);
    }

    void MainWindow::OnNavAll(IInspectable const&, RoutedEventArgs const&)
    {
        // Its latest conversation, or a new one. When that is on show already: all that it has, as for a project.
        auto status = m_page == Shown::Chat ? Status(Panel()->Id()) : nullptr;
        auto project = status ? status->Find(L"project") : nullptr;
        auto latest = m_model.LatestForAll();
        if (project && IsCentral(static_cast<long long>(project->AsNumber().value_or(0))) && !latest.empty()) ShowTokens({}, AllProjects(), true);
        else if (!latest.empty()) Open(latest);
        else OnNavAllNew(nullptr, nullptr);
        // The press has turned it, whatever is on show.
        MarkAll();
        if (Nav().DisplayMode() != Controls::NavigationViewDisplayMode::Expanded) Nav().IsPaneOpen(false);
    }

    void MainWindow::OnNavAllNew(IInspectable const&, RoutedEventArgs const&)
    {
        BeginNew(::Agentur::Core::Central::Folder());
    }

    void MainWindow::OnNavAllMenu(UIElement const&, Input::ContextRequestedEventArgs const& e)
    {
        e.Handled(true);
        auto id = AllProjects();
        if (!id) return;
        Controls::MenuFlyout menu;
        auto add = [&](wchar_t const* text, std::function<void()> what)
        {
            Controls::MenuFlyoutItem each;
            each.Text(Strings::Get(text));
            each.Click([what = std::move(what)](auto&&, auto&&) { what(); });
            menu.Items().Append(each);
        };
        add(L"NewConversation", [this] { OnNavAllNew(nullptr, nullptr); });
        add(L"TokensChats", [this, id] { ShowTokens({}, id, true); });
        menu.Items().Append(Controls::MenuFlyoutSeparator());
        add(L"ResourceUse", [this, id] { ShowUse({}, std::to_wstring(id)); });
        add(L"TokenUse", [this, id] { ShowTokens({}, id); });
        add(L"MenuLimits", [this, id] { LimitAsync(id); });
        Windows::Foundation::Point at{};
        Controls::Primitives::FlyoutShowOptions options;
        if (e.TryGetPosition(NavAll(), at)) options.Position(at);
        else options.Placement(Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
        menu.ShowAt(NavAll(), options);
    }

    void MainWindow::DrawAll(bool compact)
    {
        auto row = m_model.AllProjects(Say());
        NavAll().Width(compact ? 40 : std::numeric_limits<double>::quiet_NaN());
        NavAll().HorizontalAlignment(compact ? HorizontalAlignment::Left : HorizontalAlignment::Stretch);
        NavAllText().Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
        NavAllNew().Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
        // Beside the icons there is no room: it speaks for its conversations, as a closed project does.
        NavAllSign().Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
        auto tip = Strings::Get(L"AllProjectsTip");
        Controls::ToolTipService::SetToolTip(NavAll(), box_value(compact ? row.Title + L"\n" + tip : tip));
        if (m_allDrawn && *m_allDrawn == row && m_allCompact == compact) return;
        m_allDrawn = row;
        m_allCompact = compact;
        bool sign = row.Shows != ::Agentur::Core::Ui::Sign::None;
        NavAllSign().Child(sign && !compact ? ::Agentur::Icons::Of(row.Shows, true) : nullptr);
        NavAllIcon().Child(sign && compact ? ::Agentur::Icons::Of(row.Shows, true) : ::Agentur::Icons::Get(L"chat"));
        Automation::AutomationProperties::SetName(NavAll(), row.Spoken);
    }

    void MainWindow::HearLine()
    {
        std::function<FrameworkElement(DependencyObject const&)> find = [&](DependencyObject const& in) -> FrameworkElement
        {
            for (int i = 0; i < Media::VisualTreeHelper::GetChildrenCount(in); ++i)
            {
                auto child = Media::VisualTreeHelper::GetChild(in, i);
                if (auto element = child.try_as<FrameworkElement>(); element && element.Name() == L"VisualItemsSeparator") return element;
                if (auto found = find(child)) return found;
            }
            return nullptr;
        };
        // WinUI's own name for the line under the list. While it is there, ours is not, or there would be two.
        auto line = find(Nav());
        if (!line) return;
        // As faint as ours, whose place it takes.
        line.Opacity(NavFootLine().Opacity());
        auto follow = [this](DependencyObject const& of, auto&&) { NavFootLine().Visibility(of.as<UIElement>().Visibility() == Visibility::Visible ? Visibility::Collapsed : Visibility::Visible); };
        line.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(), follow);
        follow(line, nullptr);
    }

    void MainWindow::PlaceTodo(bool compact)
    {
        NavTokens().Width(compact ? 40 : std::numeric_limits<double>::quiet_NaN());
        NavTokensText().Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
        Controls::ToolTipService::SetToolTip(NavTokens(), compact ? box_value(Strings::Get(L"TokenUse")) : nullptr);
        NavTodo().Width(compact ? 40 : std::numeric_limits<double>::quiet_NaN());
        NavTodoText().Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
        Controls::Grid::SetColumn(NavTodoCount(), compact ? 0 : 2);
        NavTodoCount().HorizontalAlignment(compact ? HorizontalAlignment::Right : HorizontalAlignment::Center);
        NavTodoCount().VerticalAlignment(compact ? VerticalAlignment::Top : VerticalAlignment::Center);
        NavTodoCount().Margin(compact ? Thickness{ 0, 2, 2, 0 } : Thickness{ 0, 0, 14, 0 });
        Controls::ToolTipService::SetToolTip(NavTodo(), compact ? box_value(Strings::Get(L"TodoPage")) : nullptr);
    }

    fire_and_forget MainWindow::ReadTodoAsync()
    {
        if (!m_services || m_readingTodo)
        {
            m_readTodoAgain = m_readingTodo;
            co_return;
        }
        m_readingTodo = true;
        auto strong = get_strong();
        apartment_context ui;
        do
        {
            m_readTodoAgain = false;
            std::vector<std::wstring> folders;
            for (auto const& each : m_services->Projects)
                if (!each.Gone && !each.Hidden && !::Agentur::Core::Central::Is(each.Folder) && std::none_of(folders.begin(), folders.end(), [&](auto const& other) { return Todo::SameFolder(each.Folder, other); })) folders.push_back(each.Folder);
            // One of them may be on a slow drive.
            co_await resume_background();
            Todo::List all;
            std::vector<std::wstring> unread, bare;
            for (auto const& folder : folders)
            {
                Todo::File file(folder);
                auto its = file.Read();
                if (!file.Exists()) bare.push_back(folder);
                else if (!its) unread.push_back(folder);
                else all.Items.insert(all.Items.end(), its->Items.begin(), its->Items.end());
            }
            co_await ui;
            if (m_forget.empty()) co_return;
            m_todo = std::move(all);
            m_todoUnread = std::move(unread);
            m_todoBare = std::move(bare);
            m_todoKnown = true;
            CountTodo();
            DrawTodo();
        } while (m_readTodoAgain);
        m_readingTodo = false;
    }

    void MainWindow::DrawTodo()
    {
        if (!m_list || !m_todoKnown) return;
        if (m_page == Shown::Tokens && m_projectTab == ProjectTab::Todo)
        {
            for (auto const& each : m_services->Projects)
            {
                if (each.Id != m_tokensProject) continue;
                Todo::List its;
                std::vector<std::wstring> unread, bare;
                auto same = [&](std::wstring const& folder) { return Todo::SameFolder(folder, each.Folder); };
                std::copy_if(m_todo.Items.begin(), m_todo.Items.end(), std::back_inserter(its.Items), [&](auto const& item) { return same(item.Project); });
                std::copy_if(m_todoUnread.begin(), m_todoUnread.end(), std::back_inserter(unread), same);
                std::copy_if(m_todoBare.begin(), m_todoBare.end(), std::back_inserter(bare), same);
                auto view = Todo::Page(its, Todo::Today(), ::Agentur::Core::Time::Now(), Say(), Strings::Language(), unread, bare, true);
                view.Set(L"tabs", ProjectTabs());
                m_list->Show(Chat::Visible(Strings::Project(each.Folder)), view);
            }
            return;
        }
        if (m_page != Shown::Todo) return;
        m_list->Show(Strings::Get(L"TodoPage"), Todo::Page(m_todo, Todo::Today(), ::Agentur::Core::Time::Now(), Say(), Strings::Language(), m_todoUnread, m_todoBare));
    }

    void MainWindow::CountTodo()
    {
        auto count = Todo::Pressing(m_todo, Todo::Today());
        if (count) NavTodoCount().Value(count);
        NavTodoCount().Visibility(count ? Visibility::Visible : Visibility::Collapsed);
        auto name = Strings::Get(L"TodoPage");
        Automation::AutomationProperties::SetName(NavTodo(), count ? name + L", " + Strings::Format(L"TodoPressing", { std::to_wstring(count) }) : name);
    }

    void MainWindow::DoTodo(std::wstring const& key)
    {
        auto [number, project] = Todo::WhichOf(key);
        if (key.starts_with(L"fill ")) return (void)BeginInAsync(project, false, Strings::Get(L"TodoMessageFill"));
        Todo::File file(project);
        if (key.starts_with(L"start "))
        {
            auto list = file.Read();
            auto item = list ? list->Find(number) : nullptr;
            // An agent may have been first.
            if (!item || item->Done > 0) return (void)ReadTodoAsync();
            BeginInAsync(item->Project, false, key.starts_with(L"start group ") ? Todo::MessageForGroup(*list, *item, Say()) : Todo::MessageFor(*item, Say()));
            return;
        }
        file.Change([&, number = number](Todo::List& list)
        {
            if (key.starts_with(L"delete ")) std::erase_if(list.Items, [&](auto const& each) { return each.Number == number; });
            else if (auto item = list.Find(number)) item->Done = key.starts_with(L"done ") ? ::Agentur::Core::Time::Now() : 0;
        });
        ReadTodoAsync();
    }

    // ------------------------------------------------ a project's page

    std::wstring MainWindow::ProjectOfTasks() const
    {
        if (m_page == Shown::Tokens && (m_projectTab == ProjectTab::Tasks || m_projectTab == ProjectTab::History))
            for (auto const& each : m_services->Projects)
                if (each.Id == m_tokensProject) return each.Folder;
        return {};
    }

    void MainWindow::ShowProjectTab(ProjectTab tab)
    {
        m_projectTab = m_place.Tab = tab;
        if (tab == ProjectTab::Tokens)
        {
            DrawTokens();
            AskTokens();
        }
        else if (tab == ProjectTab::Conversations) DrawConversations();
        else if (tab == ProjectTab::Settings)
        {
            DrawProjectSettings();
            Ask(Link::Type::LookAtServers, { { L"project", static_cast<double>(m_tokensProject) } });
        }
        else if (tab == ProjectTab::Todo)
        {
            DrawTodo();
            ReadTodoAsync();
        }
        else
        {
            DrawTasks();
            ReadTasksAsync();
        }
    }

    Value MainWindow::ProjectTabs() const
    {
        auto tabs = Value::MakeArray();
        auto add = [&](wchar_t const* text, ProjectTab tab)
        {
            auto one = Value::MakeObject();
            one.Set(L"key", L"tab " + std::to_wstring(static_cast<int>(tab)));
            one.Set(L"text", Strings::Get(text));
            one.Set(L"on", tab == m_projectTab);
            tabs.Append(one);
        };
        bool central = IsCentral(m_tokensProject);
        if (!central)
        {
            add(L"Tasks", ProjectTab::Tasks);
            add(L"TodoPage", ProjectTab::Todo);
            add(L"TokenUse", ProjectTab::Tokens);
            add(L"History", ProjectTab::History);
        }
        add(L"TokensChats", ProjectTab::Conversations);
        if (central) add(L"TokenUse", ProjectTab::Tokens);
        add(L"TraySettings", ProjectTab::Settings);
        return tabs;
    }

    void MainWindow::DrawTasks()
    {
        auto folder = ProjectOfTasks();
        if (!m_list || folder.empty()) return;
        auto view = Value::MakeObject();
        view.Set(L"tabs", ProjectTabs());
        if (m_projectTab == ProjectTab::Tasks)
        {
            auto update = Value::MakeObject();
            update.Set(L"key", L"update tasks");
            update.Set(L"text", Strings::Get(L"TasksUpdate"));
            view.Set(L"action", update);
        }
        if (m_boardKnown)
        {
            auto groups = Value::MakeArray();
            if (m_board && m_projectTab == ProjectTab::History) groups = Tasks::History(m_board->Is, Say(), ::Agentur::Core::Time::Now(), Strings::Language());
            else if (m_board)
                if (auto left = Tasks::Group(m_board->Is, Say()); left.Find(L"features") || !left.Find(L"rows")->Items().empty()) groups.Append(left);
            if (groups.Items().empty()) view.Set(L"nothing", Strings::Get(m_projectTab == ProjectTab::History ? L"HistoryNothing" : L"TasksNothing"));
            view.Set(L"groups", groups);
        }
        m_list->Show(Chat::Visible(Strings::Project(folder)), view);
    }

    void MainWindow::DrawConversations()
    {
        if (!m_list || m_page != Shown::Tokens || m_projectTab != ProjectTab::Conversations) return;
        for (auto const& each : m_services->Projects)
        {
            if (each.Id != m_tokensProject) continue;
            auto view = Value::MakeObject();
            view.Set(L"tabs", ProjectTabs());
            auto groups = m_model.List(each.Id, ::Agentur::Core::Time::Now(), Say());
            if (groups.Items().empty()) view.Set(L"nothing", Strings::Get(L"ConversationsNothing"));
            view.Set(L"groups", groups);
            m_list->Show(Chat::Visible(Strings::Project(each.Folder)), view);
        }
    }

    // ----------------------------------------------- what was allowed

    void MainWindow::ShowPermissions()
    {
        m_syncing = true;
        Nav().SelectedItem(nullptr);
        m_syncing = false;
        ShowPage(Shown::Permissions);
    }

    // ------------------------------------------------------- the tokens

    bool MainWindow::IsCentral(long long project) const
    {
        return std::any_of(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == project && ::Agentur::Core::Central::Is(each.Folder); });
    }

    void MainWindow::ShowTokens(std::wstring const& id, long long project, bool tasks)
    {
        // "All projects" has no tasks: those are in each project's folder.
        m_projectTab = !tasks || !project ? ProjectTab::Tokens : IsCentral(project) ? ProjectTab::Conversations : ProjectTab::Tasks;
        m_tokensOf = id;
        m_tokensProject = project;
        m_syncing = true;
        Nav().SelectedItem(nullptr);
        m_syncing = false;
        ShowPage(Shown::Tokens);
    }

    void MainWindow::AskTokens() { Ask(Link::Type::Tokens, { { L"id", m_tokensOf }, { L"project", static_cast<double>(m_tokensProject) } }); }

    void MainWindow::DrawTokens()
    {
        if (!m_list || m_page != Shown::Tokens || m_projectTab != ProjectTab::Tokens) return;
        bool all = m_tokensOf.empty() && !m_tokensProject;
        m_tokens.OfWhat = all ? Strings::Get(L"TokensProjects") : m_tokensProject ? Strings::Get(L"TokensChats") : L"";
        m_tokens.Link = all ? L"project:" : L"chat:";
        auto view = m_tokensKnown ? ::Agentur::Core::Usage::TokenView(m_tokens, ::Agentur::Core::Time::Now(), Say(), Strings::Language()) : Value::MakeObject();

        // Where it is: all projects > the project > the conversation.
        auto path = Value::MakeArray();
        auto step = [&](std::wstring const& text, std::wstring const& key)
        {
            auto one = Value::MakeObject();
            one.Set(L"text", text);
            if (!key.empty()) one.Set(L"key", key);
            path.Append(one);
        };
        auto title = Strings::Get(L"TokenUse");
        step(Strings::Get(L"TokensProjects"), all ? L"" : L"project:0");
        auto project = m_tokensProject;
        auto status = Status(m_tokensOf);
        if (status)
            if (auto its = status->Find(L"project")) project = static_cast<long long>(its->AsNumber().value_or(0));
        for (auto const& each : m_services->Projects)
            if (each.Id == project)
            {
                auto name = Chat::Visible(Strings::Project(each.Folder));
                if (!m_tokensOf.empty()) step(name, L"project:" + std::to_wstring(project));
                else
                {
                    title = name;
                    view.Set(L"tabs", ProjectTabs());
                }
            }
        if (status) step(TextOf(*status, L"title"), L"");
        view.Set(L"path", path);
        m_list->Show(title, view);
    }

    void MainWindow::DrawProjectSettings()
    {
        if (!m_list || m_page != Shown::Tokens || m_projectTab != ProjectTab::Settings) return;
        for (auto const& each : m_services->Projects)
        {
            if (each.Id != m_tokensProject) continue;
            auto view = Value::MakeObject();
            view.Set(L"tabs", ProjectTabs());
            if (!::Agentur::Core::Central::Is(each.Folder))
            {
                view.Set(L"reads", ReadsOf(each));
            }
            view.Set(L"limits", LimitsOf(each));
            view.Set(L"servers", ServersOf(each.Id));
            m_list->Show(Chat::Visible(Strings::Project(each.Folder)), view);
        }
    }

    void MainWindow::OnServers(Value const& message)
    {
        auto project = message.Find(L"project");
        auto id = project ? static_cast<long long>(project->AsNumber().value_or(0)) : 0;
        m_servers[{ id, TextOf(message, L"agent") }] = message;
        if (id == m_tokensProject) DrawProjectSettings();
    }

    Value MainWindow::ServersOf(long long project) const
    {
        auto sections = Value::MakeArray();
        for (auto const& agent : Agents::All())
        {
            auto told = m_servers.find({ project, agent.Id });
            if (told == m_servers.end()) continue;
            auto const& is = told->second;
            bool known = IsSet(is, L"told"), locked = IsSet(is, L"switching");
            auto rows = Value::MakeArray();
            if (auto all = is.Find(L"servers"))
                for (auto const& server : Agents::ServersFromJson(all))
                {
                    std::vector<std::wstring> about;
                    auto source = server.Source;
                    if (source == L"user") about.push_back(Strings::Get(L"ServersFromUser"));
                    else if (source == L"project") about.push_back(Strings::Get(L"ServersFromProject"));
                    else if (source == L"local") about.push_back(Strings::Get(L"ServersFromLocal"));
                    else if (source == L"plugin") about.push_back(Strings::Get(L"ServersFromPlugin"));
                    else if (source == L"claudeai") about.push_back(Strings::Get(L"ServersFromClaudeAi"));
                    else if (source == L"enterprise" || source == L"managed") about.push_back(Strings::Get(L"ServersFromManaged"));
                    if (server.Tools == 1) about.push_back(Strings::Get(L"ServersTool"));
                    else if (server.Tools > 1) about.push_back(Strings::Format(L"ServersTools", { std::to_wstring(server.Tools) }));
                    if (server.State == L"pending") about.push_back(Strings::Get(L"ServersStarting"));
                    else if (server.State == L"failed") about.push_back(Strings::Get(L"ServersFailed"));
                    else if (server.State == L"needs-auth") about.push_back(Strings::Get(L"ServersSignIn"));
                    std::wstring line;
                    for (auto const& each : about) line += (line.empty() ? L"" : L" · ") + each;
                    auto keys = Value::MakeArray();
                    for (auto on : { L"0 ", L"1 " }) keys.Append(L"server " + agent.Id + L" " + on + server.Name);
                    auto row = Value::MakeObject();
                    row.Set(L"key", L"server " + agent.Id + L" " + server.Name);
                    row.Set(L"keys", keys);
                    row.Set(L"name", server.Name);
                    row.Set(L"about", line);
                    row.Set(L"on", !server.Off());
                    row.Set(L"locked", locked);
                    rows.Append(row);
                }
            auto section = Value::MakeObject();
            section.Set(L"name", Strings::Format(L"ServersTitle", { agent.Names.Tool }));
            section.Set(L"note", Strings::Format(L"ServersNote", { agent.Names.Tool }));
            section.Set(L"rows", rows);
            if (locked) section.Set(L"wait", Strings::Format(L"ServersSwitching", { agent.Names.Tool }));
            else if (!known) section.Set(L"wait", Strings::Format(L"ServersAsking", { agent.Names.Tool }));
            else if (rows.Items().empty()) section.Set(L"wait", Strings::Format(L"ServersNone", { agent.Names.Tool }));
            if (IsSet(is, L"refused"))
            {
                auto why = TextOf(is, L"why");
                section.Set(L"refused", Strings::Format(L"ServersRefused", { agent.Names.Tool }) + (why.empty() ? L"" : L" " + why));
            }
            sections.Append(section);
        }
        return sections;
    }

    void MainWindow::ProbeServers(long long project, std::wstring const& what)
    {
        if (what.empty())
        {
            ::Agentur::Trace::Log(L"probe: servers of " + std::to_wstring(project));
            ShowTokens({}, project);
            return ShowProjectTab(ProjectTab::Settings);
        }
        if (what != L"state")
        {
            ::Agentur::Trace::Log(L"probe: server " + what.substr(0, 1));
            return SwitchServer(L"claude " + what.substr(0, 1) + L" " + what.substr(what.find(L',') + 1));
        }
        // How many, not which: the names are the user's.
        for (auto const& [key, is] : m_servers)
        {
            if (key.first != project) continue;
            auto all = Agents::ServersFromJson(is.Find(L"servers"));
            auto off = std::count_if(all.begin(), all.end(), [](auto const& each) { return each.Off(); });
            auto tools = std::count_if(all.begin(), all.end(), [](auto const& each) { return each.Tools >= 0; });
            ::Agentur::Trace::Log(L"probe: servers " + key.second + L" told " + std::to_wstring(IsSet(is, L"told")) + L" asking " + std::to_wstring(IsSet(is, L"asking")) +
                L" switching " + std::to_wstring(IsSet(is, L"switching")) + L" refused " + std::to_wstring(IsSet(is, L"refused")) + L" count " + std::to_wstring(all.size()) +
                L" off " + std::to_wstring(off) + L" with tools " + std::to_wstring(tools));
        }
    }

    void MainWindow::SwitchServer(std::wstring const& what)
    {
        auto space = what.find(L' ');
        if (space == std::wstring::npos || what.size() < space + 4) return;
        auto agent = what.substr(0, space);
        bool on = what[space + 1] == L'1';
        auto server = what.substr(space + 3);
        auto told = m_servers.find({ m_tokensProject, agent });
        if (told == m_servers.end() || IsSet(told->second, L"switching")) return;
        // As it will be, until the agent has said how it is.
        auto& is = told->second;
        auto all = Agents::ServersFromJson(is.Find(L"servers"));
        for (auto& each : all)
            if (each.Name == server) each.State = on ? L"pending" : L"disabled";
        is.Set(L"servers", Agents::ToJson(all));
        is.Set(L"switching", true);
        is.Set(L"refused", false);
        DrawProjectSettings();
        Ask(Link::Type::SwitchServer, { { L"project", static_cast<double>(m_tokensProject) }, { L"agent", agent }, { L"server", server }, { L"on", on } });
    }

    Value MainWindow::ReadsOf(::Agentur::Core::Ui::Project const& project) const
    {
        namespace Instructions = ::Agentur::Core::Instructions;
        auto home = Instructions::Home();
        auto files = Value::MakeArray();
        for (auto const& file : Instructions::In(project.Folder, home, Instructions::ClaudeHome(home)))
        {
            // From the project's folder, or ~ for the user's own.
            auto name = file.Path;
            auto from = [&](std::wstring const& folder, std::wstring const& instead)
            {
                if (folder.empty() || name.size() <= folder.size() + 1 || _wcsnicmp(name.c_str(), folder.c_str(), folder.size()) != 0 || name[folder.size()] != L'\\') return false;
                name = instead + name.substr(folder.size() + 1);
                return true;
            };
            if (!from(project.Folder, L"")) from(home, L"~\\");
            std::wstring about;
            for (auto const& agent : Agents::All())
                if (std::find(file.Agents.begin(), file.Agents.end(), agent.Id) != file.Agents.end()) about += (about.empty() ? L"" : L" · ") + agent.Names.Agent;
            if (file.Everywhere) about += L" · " + Strings::Get(L"ReadsEverywhere");
            auto row = Value::MakeObject();
            row.Set(L"key", L"file " + file.Path);
            row.Set(L"name", name);
            row.Set(L"about", about);
            files.Append(row);
        }
        auto const& claude = Agents::Of(L"claude").Names.Agent;
        auto const& copilot = Agents::Of(L"copilot").Names.Agent;
        auto const& openCode = Agents::Of(L"opencode").Names.Agent;
        auto reads = Value::MakeObject();
        reads.Set(L"filesName", Strings::Get(L"ReadsFilesTitle"));
        reads.Set(L"files", files);
        if (files.Items().empty()) reads.Set(L"filesNone", Strings::Get(L"ReadsFilesNone"));
        reads.Set(L"filesNote", Strings::Get(L"ReadsFilesNote"));

        reads.Set(L"ownName", Strings::Get(L"ReadsOwnTitle"));
        reads.Set(L"own", project.Instructions);
        reads.Set(L"ownMost", static_cast<double>(MostInstructions));
        reads.Set(L"ownHint", Strings::Get(L"ReadsOwnHint"));
        reads.Set(L"ownNote", Strings::Format(L"ReadsOwnNote", { claude, copilot, openCode }));

        auto folders = Value::MakeArray();
        for (auto const& each : project.Folders)
        {
            auto row = Value::MakeObject();
            row.Set(L"key", L"folders remove " + each);
            row.Set(L"name", each);
            if (auto is = GetFileAttributesW(each.c_str()); is == INVALID_FILE_ATTRIBUTES || !(is & FILE_ATTRIBUTE_DIRECTORY)) row.Set(L"about", Strings::Get(L"ReadsFoldersGone"));
            folders.Append(row);
        }
        reads.Set(L"foldersName", Strings::Get(L"ReadsFoldersTitle"));
        reads.Set(L"folders", folders);
        if (folders.Items().empty()) reads.Set(L"foldersNone", Strings::Get(L"ReadsFoldersNone"));
        if (project.Folders.size() < MostFolders) reads.Set(L"add", Strings::Get(L"ReadsFoldersAdd"));
        reads.Set(L"remove", Strings::Get(L"ReadsFoldersRemove"));
        reads.Set(L"foldersNote", Strings::Format(L"ReadsFoldersNote", { claude, copilot, openCode }));
        return reads;
    }

    void MainWindow::SetReads(std::wstring const& what)
    {
        auto found = std::find_if(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == m_tokensProject; });
        if (found == m_services->Projects.end() || ::Agentur::Core::Central::Is(found->Folder)) return;
        if (what.starts_with(L"file "))
        {
            // Only on the page it was clicked in.
            ::Agentur::FileView::Open(*m_services->Git, what.substr(5), found->Folder, [weak = get_weak(), list = m_list](Value const& told)
            {
                if (auto self = weak.get(); self && self->m_list == list) list->ShowFile(told);
            });
            return;
        }
        if (what == L"folders add") return (void)AddFolderAsync(found->Id);
        if (what.starts_with(L"folders remove "))
        {
            auto folders = found->Folders;
            std::erase(folders, what.substr(15));
            Ask(Link::Type::ShapeProject, { { L"project", static_cast<double>(found->Id) }, { L"folders", ::Agentur::Core::Ui::FoldersToJson(folders) } });
            return;
        }
        auto text = what.substr(13);
        if (text.size() > MostInstructions) text.resize(MostInstructions);
        if (text != found->Instructions) Ask(Link::Type::ShapeProject, { { L"project", static_cast<double>(found->Id) }, { L"instructions", text } });
    }

    fire_and_forget MainWindow::AddFolderAsync(long long id)
    {
        if (m_asking) co_return;
        auto strong = get_strong();
        com_ptr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) co_return;
        FILEOPENDIALOGOPTIONS options{};
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        com_ptr<IShellItem> chosen;
        PWSTR path{};
        m_asking = true;
        bool picked = dialog->Show(Microsoft::UI::GetWindowFromWindowId(AppWindow().Id())) == S_OK && dialog->GetResult(chosen.put()) == S_OK &&
                      chosen->GetDisplayName(SIGDN_FILESYSPATH, &path) == S_OK;
        m_asking = false;
        if (!picked) co_return;
        std::wstring folder = path;
        CoTaskMemFree(path);
        while (folder.size() > 3 && folder.back() == L'\\') folder.pop_back();
        // As it is now: the host may have told of a change meanwhile.
        auto found = std::find_if(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == id; });
        if (found == m_services->Projects.end() || found->Folders.size() >= MostFolders) co_return;
        auto folders = found->Folders;
        auto same = [&](std::wstring const& each) { return _wcsicmp(each.c_str(), folder.c_str()) == 0; };
        // The project's own is read anyway.
        if (same(found->Folder) || std::any_of(folders.begin(), folders.end(), same)) co_return;
        folders.push_back(folder);
        Ask(Link::Type::ShapeProject, { { L"project", static_cast<double>(id) }, { L"folders", ::Agentur::Core::Ui::FoldersToJson(folders) } });
    }

    Value MainWindow::LimitsOf(::Agentur::Core::Ui::Project const& project) const
    {
        MEMORYSTATUSEX pc{ sizeof(pc) };
        GlobalMemoryStatusEx(&pc);
        auto fields = Value::MakeArray();
        auto field = [&](wchar_t const* key, wchar_t const* text, int value, double least, double most)
        {
            auto one = Value::MakeObject();
            one.Set(L"key", key);
            one.Set(L"text", Strings::Get(text));
            one.Set(L"value", value);
            one.Set(L"least", least);
            one.Set(L"most", most);
            fields.Append(one);
        };
        field(L"limit cpu ", L"LimitsCpu", project.CpuLimit, ::Agentur::Core::AppSettings::MinCpuLimit, 100);
        field(L"limit memory ", L"LimitsMemory", project.MemoryLimit, 1, (std::max)(1.0, std::ceil(static_cast<double>(pc.ullTotalPhys) / (1ull << 30))));
        auto limits = Value::MakeObject();
        limits.Set(L"name", Strings::Format(L"LimitsTitle", { Chat::Visible(Strings::Project(project.Folder)) }));
        limits.Set(L"none", Strings::Get(L"LimitsNone"));
        limits.Set(L"fields", fields);
        limits.Set(L"note", (m_services->LimitRefused ? Strings::Get(L"LimitRefused") + L" " : L"") + Strings::Get(L"LimitsMemoryText"));
        limits.Set(L"full", Strings::Get(L"LimitsFull"));
        limits.Set(L"fullOn", project.FullSpeed);
        return limits;
    }

    void MainWindow::SetLimit(std::wstring const& what)
    {
        for (auto const& each : m_services->Projects)
        {
            if (each.Id != m_tokensProject) continue;
            double cpu = each.CpuLimit, memory = each.MemoryLimit;
            bool full = each.FullSpeed;
            // Emptied is no limit, and so is all of the CPU.
            auto number = _wtoi(what.substr(what.find(L' ') + 1).c_str());
            if (what.starts_with(L"cpu ")) cpu = number ? ::Agentur::Core::AppSettings::CpuLimitOf(number) : 0;
            else if (what.starts_with(L"memory ")) memory = (std::max)(0, number);
            else full = number != 0;
            Ask(Link::Type::LimitProject, { { L"project", static_cast<double>(each.Id) }, { L"cpuLimit", cpu }, { L"memoryLimit", memory }, { L"fullSpeed", full } });
            return;
        }
    }

    Chat::Setting MainWindow::SettingOf(std::wstring const& id) const
    {
        auto status = Status(id);
        auto const& agent = Agents::Of(status ? TextOf(*status, L"agent") : std::wstring());
        return { Say(), status ? TextOf(*status, L"folder") : std::wstring(), agent.Names };
    }

    void MainWindow::DrawPermissions()
    {
        if (!m_list) return;
        auto view = Value::MakeObject();
        if (m_permissionsKnown)
        {
            auto groups = Chat::PermissionGroups(m_permissions, [this](std::wstring const& id) { return SettingOf(id); }, ::Agentur::Core::Time::Now(), Strings::Language());
            if (groups.Items().empty()) view.Set(L"nothing", Strings::Get(L"PermissionNothing"));
            if (m_morePermissions) view.Set(L"note", Strings::Format(L"PermissionMost", { std::to_wstring(m_permissions.size()) }));
            view.Set(L"groups", groups);
        }
        m_list->Show(Strings::Get(L"PermissionHistory"), view);
    }

    void MainWindow::OnPermissions(Value const& message)
    {
        if (m_page != Shown::Permissions || !m_list) return;
        if (auto answer = message.Find(L"answer"))
        {
            auto one = Chat::Answered::FromJson(*answer);
            auto details = Value::MakeObject();
            details.Set(L"blocks", Chat::PermissionBlocks(one, SettingOf(one.Conversation)));
            if (auto status = Status(one.Conversation); status && !IsSet(*status, L"hidden")) details.Set(L"link", TextOf(*status, L"title"));
            m_list->Tell(std::to_wstring(one.Number), details);
            return;
        }
        m_permissions.clear();
        if (auto answers = message.Find(L"answers"))
            for (auto const& each : answers->Items()) m_permissions.push_back(Chat::Answered::FromJson(each));
        auto more = message.Find(L"more");
        m_morePermissions = more && more->AsNumber().value_or(0) > 0;
        m_permissionsKnown = true;
        DrawPermissions();
    }

    // ------------------------------------------- begun with something to say

    void MainWindow::ContinueWith(std::wstring const& id, std::wstring const& agent) { Ask(Link::Type::HandOver, { { L"id", id }, { L"agent", agent } }); }

    void MainWindow::PutInBox(std::wstring const& text)
    {
        for (auto const& each : m_panels) each->KeepDraft();
        auto& draft = m_services->Drafts[std::wstring()];
        // One put there before that was neither sent nor changed was for something else.
        auto own = Chat::OwnWords(draft.Text, std::exchange(m_services->Put, text));
        // The box has line breaks of its own.
        auto there = own;
        std::replace(there.begin(), there.end(), L'\r', L'\n');
        // Not the same one twice, and beside what the user was about to say.
        draft.Text = there.find(Chat::WithoutNotes(text)) != std::wstring::npos ? own : own.empty() ? text : own + L"\n\n" + text;
        TellBox();
    }

    void MainWindow::ClearBox()
    {
        // A new conversation begins with nothing in the box, also not what the user wrote in the last one.
        // What Agentur has to say in it is put there after this.
        for (auto const& each : m_panels) each->KeepDraft();
        auto& draft = m_services->Drafts[std::wstring()];
        m_services->Put.clear();
        if (draft.Text.empty() && draft.Files.empty()) return;
        draft = {};
        TellBox();
    }

    void MainWindow::TellBox()
    {
        auto const& draft = m_services->Drafts[std::wstring()];
        auto message = draft.ToJson();
        message.Set(L"type", Link::Type::Draft);
        message.Set(L"id", L"");
        // As in ChatPanel::KeepDraft.
        message.Set(L"text", Chat::OwnWords(draft.Text, m_services->Put));
        m_services->Send(message);
        for (auto const& each : m_panels) each->TakeDraft();
    }
}
