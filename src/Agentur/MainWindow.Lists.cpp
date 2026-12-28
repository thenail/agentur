#include "pch.h"
#include "MainWindow.xaml.h"
#include "Chat/Words.h"
#include "Link.h"
#include "Native/Editor.h"
#include "Strings.h"
#include "Tasks/View.h"
#include "Times.h"
#include "Todo/TodoView.h"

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
        bool shown = m_page == Shown::Permissions || m_page == Shown::Tokens || m_page == Shown::Todo;
        ListPlace().Visibility(shown ? Visibility::Visible : Visibility::Collapsed);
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
        auto editTask = [with](std::wstring const& key) { with(key, [](auto const& board, auto const& task) { ::Agentur::Native::Editor::Open(task.File, board.Folder); }); };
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
        // WinUI's own name for the line under the list. Without it there is none on top.
        auto line = find(Nav());
        if (!line) return;
        auto follow = [this](DependencyObject const& of, auto&&) { NavLine().Opacity(of.as<UIElement>().Visibility() == Visibility::Visible ? 1 : 0); };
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
                if (!each.Gone && !each.Hidden && std::none_of(folders.begin(), folders.end(), [&](auto const& other) { return Todo::SameFolder(each.Folder, other); })) folders.push_back(each.Folder);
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
                m_list->Show(Chat::Visible(Chat::FileName(each.Folder)), view);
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
        else if (tab == ProjectTab::Settings) DrawProjectSettings();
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
        add(L"Tasks", ProjectTab::Tasks);
        add(L"TodoPage", ProjectTab::Todo);
        add(L"TokenUse", ProjectTab::Tokens);
        add(L"History", ProjectTab::History);
        add(L"TokensChats", ProjectTab::Conversations);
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
        m_list->Show(Chat::Visible(Chat::FileName(folder)), view);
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
            m_list->Show(Chat::Visible(Chat::FileName(each.Folder)), view);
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

    void MainWindow::ShowTokens(std::wstring const& id, long long project, bool tasks)
    {
        m_projectTab = tasks && project ? ProjectTab::Tasks : ProjectTab::Tokens;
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
        m_tokens.Line = m_tokensProject != 0;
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
        step(Strings::Get(L"TokensAll"), all ? L"" : L"project:0");
        auto project = m_tokensProject;
        auto status = Status(m_tokensOf);
        if (status)
            if (auto its = status->Find(L"project")) project = static_cast<long long>(its->AsNumber().value_or(0));
        for (auto const& each : m_services->Projects)
            if (each.Id == project)
            {
                auto name = Chat::Visible(Chat::FileName(each.Folder));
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
            view.Set(L"limits", LimitsOf(each));
            m_list->Show(Chat::Visible(Chat::FileName(each.Folder)), view);
        }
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
        limits.Set(L"name", Strings::Format(L"LimitsTitle", { Chat::Visible(Chat::FileName(project.Folder)) }));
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
        // The box has line breaks of its own.
        auto there = draft.Text;
        std::replace(there.begin(), there.end(), L'\r', L'\n');
        // One put there before that was neither sent nor changed was for something else.
        if (auto at = m_putInBox.empty() ? std::wstring::npos : there.find(m_putInBox); at != std::wstring::npos)
        {
            there.erase(at, m_putInBox.size());
            there.erase(there.find_last_not_of(L'\n') + 1);
            draft.Text = there;
        }
        // Not the same one twice, and beside what the user was about to say.
        if (there.find(::Agentur::Core::Chat::WithoutNotes(text)) == std::wstring::npos) draft.Text = draft.Text.empty() ? text : draft.Text + L"\n\n" + text;
        m_putInBox = text;
        auto message = draft.ToJson();
        message.Set(L"type", Link::Type::Draft);
        message.Set(L"id", L"");
        m_services->Send(message);
        for (auto const& each : m_panels) each->TakeDraft();
    }
}
