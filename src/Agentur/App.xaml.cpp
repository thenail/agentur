#include "pch.h"
#include "App.xaml.h"
#include "CommandLine.h"
#include "Strings.h"
#include "Trace.h"
#include "Native/Crash.h"
#include "Look.h"
#include "Native/TextScale.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
namespace Link = ::Agentur::Link;

namespace winrt::Agentur::implementation
{
    namespace
    {
        /// With its page, which takes a second to come and much memory. After
        /// that the host has a new one wait, without a page.
        constexpr auto Linger = std::chrono::minutes(10);

        Link::Message FirstAsked()
        {
            using namespace ::Agentur;
            if (CommandLine::Has(L"--settings")) return Link::Make(Link::Type::OpenSettings);
            if (CommandLine::Has(L"--wait")) return Link::Make(Link::Type::Wait);
            if (CommandLine::Has(L"--quick")) return Link::Make(Link::Type::OpenQuick);
            if (auto id = CommandLine::Value(L"--open"))
            {
                auto message = Link::Make(Link::Type::OpenConversation);
                message.Set(L"id", *id);
                return message;
            }
            if (auto project = CommandLine::Value(L"--use"))
            {
                auto message = Link::Make(Link::Type::OpenUse);
                message.Set(L"project", *project);
                return message;
            }
            return Link::Make(Link::Type::OpenMain);
        }
    }

    App::App()
    {
        // --theme=light|dark: before any resources load.
        if (auto theme = ::Agentur::CommandLine::Value(L"--theme"))
        {
            if (_wcsicmp(theme->c_str(), L"dark") == 0) RequestedTheme(ApplicationTheme::Dark);
            if (_wcsicmp(theme->c_str(), L"light") == 0) RequestedTheme(ApplicationTheme::Light);
        }

        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            wchar_t code[16];
            swprintf_s(code, L"0x%08X", static_cast<unsigned>(e.Exception()));
            ::Agentur::Trace::Log(std::wstring(L"ui: unhandled ") + code + L" " + std::wstring(e.Message()));
            ::Agentur::Native::Crash::WriteLastThrown();
        });
    }

    void App::OnLaunched(LaunchActivatedEventArgs const&)
    {
        // Only Close ends this process.
        DispatcherShutdownMode(DispatcherShutdownMode::OnExplicitShutdown);
        // Again, now the framework is up: in case it put its own in place.
        ::Agentur::Native::Crash::Install(L"ui");
        ::Agentur::Trace::Log(L"ui: startup");
        ::Agentur::Strings::UseDisplayLanguage();

        m_services.SaveSettings = [this]
        {
            auto message = Link::Make(Link::Type::SaveSettings);
            message.Set(L"settings", m_services.Settings.ToJson());
            m_link->Post(m_host, message);
        };

        // The controls hear of another accent colour by themselves, the pages do not.
        m_colours.ColorValuesChanged([this, queue = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread()](auto&&, auto&&)
        {
            queue.TryEnqueue([this]
            {
                if (m_exiting || !m_ready) return;
                ::Agentur::Look::Changed();
                m_services.SettingsChanged();
            });
        });

        m_services.Git = std::make_unique<::Agentur::Repositories>(Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread());
        m_services.Send = [this](Link::Message const& message) { if (m_link) m_link->Post(m_host, message); };
        m_services.Looks = [this](int window, std::vector<std::wstring> const& ids, bool front) { Looks(window, ids, front); };
        m_services.Quick = [this](std::wstring const& text)
        {
            if (text.empty()) OpenQuick();
            else if (m_quick) m_quick->Panel()->Write(text);
        };

        // WebView2 keeps its profile beside the settings, not beside the exe,
        // which an installed copy may not be able to write to.
        SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER",
                                (::Agentur::Core::AppSettings::DefaultDirectory() + L"\\WebView2").c_str());

        m_link = std::make_unique<Link::Endpoint>(Link::UiClass, [this](Link::Message const& m) { OnMessage(m); });
        if (auto host = ::Agentur::CommandLine::Value(L"--host"))
            m_host = reinterpret_cast<HWND>(static_cast<UINT_PTR>(_wcstoui64(host->c_str(), nullptr, 10)));

        auto hello = Link::Make(Link::Type::Hello);
        hello.Set(L"hwnd", static_cast<double>(reinterpret_cast<UINT_PTR>(m_link->Hwnd())));
        if (!m_link->Send(m_host, hello))
        {
            ::Agentur::Trace::Log(L"ui: no host to talk to - exiting");
            Exit();
            return;
        }

        m_helloTimeout = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().CreateTimer();
        m_helloTimeout.Interval(std::chrono::seconds(5));
        m_helloTimeout.IsRepeating(false);
        m_helloTimeout.Tick([this](auto&&, auto&&)
        {
            if (m_ready) return;
            ::Agentur::Trace::Log(L"ui: the host never answered - exiting");
            Exit();
        });
        m_helloTimeout.Start();
    }

    void App::OnMessage(Link::Message const& message)
    {
        if (m_exiting) return;
        auto type = Link::TypeOf(message);

        if (type == Link::Type::State || type == Link::Type::Settings)
        {
            if (auto settings = message.Find(L"settings"))
            {
                m_services.Settings = ::Agentur::Core::AppSettings::FromJson(*settings);
                ::Agentur::Native::TextScale::Choose(m_services.Settings.TextSize);
                ::Agentur::Look::Choose(m_services.Settings.Theme);
            }
            if (!m_ready && type == Link::Type::State)
            {
                m_ready = true;
                m_helloTimeout.Stop();
                Do(FirstAsked());
            }
            else
            {
                m_services.SettingsChanged();
                // Nothing to wait for any more.
                if (m_services.Settings.QuickShortcut.empty()) EndUnseen();
            }
        }
        else if (type == Link::Type::Quit) Close();
        else if (type == Link::Type::AgentStates)
        {
            if (auto agents = message.Find(L"agents")) m_services.Agents = agents->Items();
            m_services.AgentsChanged();
        }
        else if (!m_ready) return;
        else if (type == Link::Type::Conversation)
        {
            auto conversation = message.Find(L"conversation");
            if (!conversation) return;
            auto id = ::Agentur::Core::Json::TextOf(*conversation, L"id");
            auto& all = m_services.Conversations;
            auto known = std::find_if(all.begin(), all.end(), [&](auto const& c) { return ::Agentur::Core::Json::TextOf(c, L"id") == id; });
            if (known == all.end()) all.push_back(*conversation);
            else *known = *conversation;
            m_services.ConversationChanged(id, ::Agentur::Core::Json::IsSet(message, L"show"));
        }
        else if (type == Link::Type::Deleted)
        {
            auto id = ::Agentur::Core::Json::TextOf(message, L"id");
            auto& all = m_services.Conversations;
            auto known = std::find_if(all.begin(), all.end(), [&](auto const& c) { return ::Agentur::Core::Json::TextOf(c, L"id") == id; });
            if (known == all.end()) return;
            // A chat that shows it leaves it, as when it is hidden.
            known->Set(L"hidden", true);
            known->Set(L"lost", true);
            m_services.ConversationChanged(id, false);
            m_services.Drafts.erase(id);
            std::erase_if(all, [&](auto const& c) { return ::Agentur::Core::Json::TextOf(c, L"id") == id; });
        }
        else if (type == Link::Type::Conversations)
        {
            if (auto all = message.Find(L"conversations")) m_services.Conversations = all->Items();
            if (auto drafts = message.Find(L"drafts"))
                for (auto const& [id, text] : drafts->Members()) m_services.Drafts[id] = ::Agentur::Core::Agents::Message::FromJson(text);
            m_listed = true;
            if (m_main) m_main->Begin();
            if (auto later = std::exchange(m_later, std::nullopt)) Do(*later);
        }
        else if (type == Link::Type::Commands)
        {
            auto& commands = m_services.Commands[::Agentur::Core::Json::TextOf(message, L"id")];
            commands.clear();
            using ::Agentur::Core::Json::TextOf;
            if (auto all = message.Find(L"commands"))
                for (auto const& each : all->Items()) commands.push_back({ TextOf(each, L"name"), TextOf(each, L"about"), TextOf(each, L"hint") });
        }
        else if (type == Link::Type::Projects)
        {
            m_services.Projects.clear();
            if (auto projects = message.Find(L"projects"))
                for (auto const& each : projects->Items()) m_services.Projects.push_back(::Agentur::Core::Ui::Project::FromJson(each));
            m_services.ProjectsChanged();
        }
        else if (type == Link::Type::Usage)
        {
            namespace Json = ::Agentur::Core::Json;
            if (auto shares = message.Find(L"shares")) m_services.Usage = ::Agentur::Core::Usage::Shares::FromJson(*shares);
            m_services.Takes.clear();
            if (auto labels = message.Find(L"labels"))
                for (auto const& each : labels->Items())
                    if (auto project = each.Find(L"project")) m_services.Takes[static_cast<long long>(project->AsNumber().value_or(0))] = Json::TextOf(each, L"text");
            m_services.LimitRefused = Json::IsSet(message, L"refused");
            m_services.UsageChanged();
        }
        else if (type == Link::Type::Found) m_services.Found(message);
        else if (type == Link::Type::Edits) m_services.EditsArrived(message);
        else if (type == Link::Type::Chore)
        {
            namespace Json = ::Agentur::Core::Json;
            auto folder = Json::TextOf(message, L"folder");
            auto& chore = m_services.Chores[folder];
            if (Json::IsSet(message, L"begun")) chore = { Json::TextOf(message, L"what") };
            chore.Running = chore.Running || Json::IsSet(message, L"begun");
            if (auto part = message.Find(L"part")) chore.Said.Append(*part);
            // Refused at once: what one before said stays, and one that runs
            // still does.
            if (auto problem = Json::TextOf(message, L"problem"); !problem.empty())
            {
                chore.Problem = problem;
                chore.Running = problem == L"busy";
            }
            else if (Json::IsSet(message, L"over"))
            {
                chore.Running = false;
                chore.Failed = Json::IsSet(message, L"failed");
                chore.Ended = GetTickCount64();
            }
            m_services.ChoreChanged(folder);
        }
        else if (type == Link::Type::Permissions) m_services.PermissionsArrived(message);
        else if (type == Link::Type::Tokens) m_services.TokensArrived(message);
        else if (type == Link::Type::Report) m_services.ReportArrived(message);
        else if (type == Link::Type::Servers) m_services.ServersArrived(message);
        else if (type == Link::Type::TerminalList)
        {
            m_services.Terminals.clear();
            if (auto all = message.Find(L"terminals"))
                for (auto const& each : all->Items()) m_services.Terminals.push_back(each);
            m_services.TerminalsChanged(::Agentur::Core::Json::TextOf(message, L"opened"));
        }
        else if (type == Link::Type::TerminalOutput) m_services.TerminalOutputArrived(message);
        else if (type == Link::Type::TerminalAnswer) m_services.TerminalAnswered(message);
        else if (type == Link::Type::HandOver) m_services.HandedOver(message);
        else if (type == Link::Type::Worktree) m_services.WorktreeAnswered(message);
        else if (type == Link::Type::Items) m_services.ItemsArrived(message);
        else if (type == Link::Type::ShortcutTaken)
        {
            m_services.ShortcutTaken = ::Agentur::Core::Json::IsSet(message, L"on");
            m_services.SettingsChanged();
        }
        else Do(message);
    }

    void App::Do(Link::Message const& message)
    {
        using ::Agentur::Core::Json::TextOf;
        auto type = Link::TypeOf(message);
        if (type == Link::Type::OpenMain) return OpenMain(false);
        if (type == Link::Type::OpenSettings) return OpenMain(true);
        if (type != Link::Type::OpenQuick && type != Link::Type::OpenConversation && type != Link::Type::OpenUse && type != Link::Type::Wait) return;
        if (type != Link::Type::OpenQuick && type != Link::Type::Wait) OpenMain(false);
        // The list follows at once.
        if (!m_listed)
        {
            m_later = message;
            return;
        }
        if (type == Link::Type::OpenQuick) OpenQuick();
        else if (type == Link::Type::Wait) MakeQuick();
        else if (type == Link::Type::OpenConversation) m_main->Open(TextOf(message, L"id"));
        else m_main->ShowUse({}, TextOf(message, L"project"));
    }

    void App::OpenQuick()
    {
        auto const& settings = m_services.Settings;
        // Which folder to work in is asked in the main window.
        if (std::none_of(settings.RecentFolders.begin(), settings.RecentFolders.end(),
                         [&](auto const& each) { return settings.Trusts(each) && GetFileAttributesW(each.c_str()) != INVALID_FILE_ATTRIBUTES; }))
            return OpenMain(false);
        if (m_linger) m_linger.Stop();
        MakeQuick();
        m_quick->Toggle();
    }

    void App::MakeQuick()
    {
        if (!m_quick)
        {
            m_quick = make_self<QuickWindow>();
            m_quick->Use(&m_services);
            m_quick->Hidden = [this] { EndUnseen(); };
            m_quick->OpenMain = [this](std::wstring const& id)
            {
                OpenMain(false);
                if (id.empty()) m_main->NewConversation();
                else m_main->Open(id);
            };
            m_quick->Limits = [this](long long project)
            {
                OpenMain(false);
                m_main->ChangeLimits(project);
            };
            m_quick->SetUp = [this] { OpenMain(true); };
        }
    }

    void App::Looks(int window, std::vector<std::wstring> const& ids, bool front)
    {
        m_looks[window] = { ids, front };
        auto shown = ::Agentur::Core::Json::Value::MakeArray(), seen = ::Agentur::Core::Json::Value::MakeArray();
        std::vector<std::wstring> now;
        for (auto const& [each, look] : m_looks)
            for (auto const& id : look.Ids)
            {
                shown.Append(id);
                if (!look.Front) continue;
                seen.Append(id);
                now.push_back(id);
            }
        auto message = Link::Make(Link::Type::OnShow);
        message.Set(L"ids", shown);
        m_services.Send(message);
        if (m_seen == now) return;
        m_seen = now;
        message = Link::Make(Link::Type::Seen);
        message.Set(L"ids", seen);
        m_services.Send(message);
    }

    void App::EndUnseen()
    {
        if (m_exiting || m_main || (m_quick && m_quick->IsShown())) return;
        if (m_services.Settings.QuickShortcut.empty()) return Close();
        if (!m_linger)
        {
            m_linger = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().CreateTimer();
            m_linger.Interval(Linger);
            m_linger.IsRepeating(false);
            m_linger.Tick([this](auto&&, auto&&) { if (!m_main && !(m_quick && m_quick->IsShown())) Close(); });
        }
        m_linger.Stop();
        m_linger.Start();
    }

    void App::OpenMain(bool settings)
    {
        if (!m_main)
        {
            m_main = make_self<MainWindow>();
            m_main->Use(&m_services);
            m_main->Closed([this](auto&&, auto&&)
            {
                if (m_exiting) return;
                m_main->Leave();
                Looks(0, {}, false);
                // Not from inside its own event.
                Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().TryEnqueue([this]
                {
                    m_main = nullptr;
                    EndUnseen();
                });
            });
            // Before what it begins with, which then stays behind Settings.
            if (settings) m_main->ShowSettings();
            if (m_listed) m_main->Begin();
        }
        else if (settings) m_main->ShowSettings();
        m_main->RestoreAndActivate();
        if (::Agentur::ChatProbe::Wanted() && !m_probe)
        {
            m_probe = std::make_unique<::Agentur::ChatProbe>(m_services, *m_main);
            m_probe->Start();
        }
    }

    void App::Close()
    {
        if (std::exchange(m_exiting, true)) return;
        ::Agentur::Trace::Log(L"ui: exiting");
        if (m_quick) m_quick->Leave();
        // Not from inside the window's own event.
        Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().TryEnqueue([this]
        {
            m_link.reset();
            Exit();
        });
    }
}
