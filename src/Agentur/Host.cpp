#include "pch.h"
#include "Host.h"
#include "Central.h"
#include "CommandLine.h"
#include "Native/Shell.h"
#include "Native/Toasts.h"
#include "Programs.h"
#include "Store/Store.h"
#include "Strings.h"
#include "Times.h"
#include "Trace.h"
#include <commctrl.h>

#pragma comment(lib, "comctl32.lib")

namespace Agentur
{
    namespace
    {
        enum MenuItem : UINT { MenuOpen = 1, MenuSettings, MenuQuit };
        constexpr int ShortcutId = 1;
        constexpr wchar_t MemoryTag[] = L"memory";

        std::wstring Said(wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }
    }

    Host::Host(winrt::Windows::System::DispatcherQueue const& dispatcher)
        : m_dispatcher(dispatcher), m_settings(Core::AppSettings::LoadDefault())
    {
        m_link = std::make_unique<Link::Endpoint>(Link::HostClass().c_str(), [this](Link::Message const& m) { OnMessage(m); });

        MakeConversations();
        m_tray = std::make_unique<TrayIcon>([this] { TogglePanel(); }, [this] { OnTrayRightClick(); });
        m_tray->Pressed = [this] { Open(L"--quick"); };
        Apply();
        Look();

        if (CommandLine::Has(L"--settings")) Open(L"--settings");
        else if (!Native::Shell::StartedAtSignIn()) Open(L"--main");
        // Not in the middle of all that starts with Windows.
        WaitForShortcut(std::chrono::seconds(15));
    }

    void Host::WaitForShortcut(std::chrono::seconds in)
    {
        if (!m_waitSoon)
        {
            m_waitSoon = m_dispatcher.CreateTimer();
            m_waitSoon.IsRepeating(false);
            m_waitSoon.Tick([this](auto&&, auto&&)
            {
                if (m_shortcut && !m_shortcutTaken && m_conversations && m_uiState == UiState::None) LaunchUi(L"--wait");
            });
        }
        m_waitSoon.Stop();
        m_waitSoon.Interval(in);
        m_waitSoon.Start();
    }

    void Host::MakeConversations()
    {
        m_conversations = std::make_unique<Conversations>(m_dispatcher, m_settings, [this](Core::Json::Value const& message) { Send(message); });

        m_conversations->Changed = [this] { LookSoon(); };
        m_conversations->Trust = [this](std::wstring const& folder)
        {
            if (m_settings.Trusts(folder)) return;
            m_settings.TrustedFolders.push_back(folder);
            KeepSettings();
        };
        m_conversations->MemoryRunsOut = [this](long long project, std::wstring const& name) { WarnOfMemory(project, name); };
    }

    void Host::DeleteStored()
    {
        // Everything that may hold some of it ends first: the agents, and the
        // window, which opens again with what is left.
        m_conversations.reset();
        try
        {
            Core::Store::Store(Core::Store::Store::DefaultPath()).Clear();
            Trace::Log(L"store: the conversations were deleted");
        }
        catch (Core::Store::StoreError const& e)
        {
            Trace::Log(L"store: could not be cleared: " + e.Message);
        }
        MakeConversations();
        if (m_uiState == UiState::Connected)
        {
            m_pendingAction = L"--main";
            Send(Link::Make(Link::Type::Quit));
        }
        LookSoon();
    }

    Host::~Host()
    {
        m_alive.reset();
        // Waits for a callback under way, which may be about to use this.
        if (m_uiWait) UnregisterWaitEx(m_uiWait, INVALID_HANDLE_VALUE);
        if (m_uiProcess) CloseHandle(m_uiProcess);
    }

    void Host::OnTrayRightClick()
    {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, MenuOpen, Strings::Get(L"TrayOpen").c_str());
        AppendMenuW(menu, MF_STRING, MenuSettings, Strings::Get(L"TraySettings").c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, MenuQuit, Strings::Get(L"TrayQuit").c_str());
        SetMenuDefaultItem(menu, MenuOpen, FALSE);

        // Without the foreground, the menu stays when the user clicks away.
        POINT at{};
        GetCursorPos(&at);
        SetForegroundWindow(m_tray->Hwnd());
        auto chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0, m_tray->Hwnd(),
                                     nullptr);
        DestroyMenu(menu);

        switch (chosen)
        {
        case MenuOpen: Open(L"--main"); break;
        case MenuSettings: Open(L"--settings"); break;
        case MenuQuit: AskToQuit(); break;
        }
    }

    Link::Message Host::MessageFor(std::wstring const& action)
    {
        auto after = [&](std::wstring_view name) { return action.starts_with(name) ? std::optional(action.substr(name.size())) : std::nullopt; };
        if (action == L"--settings") return Link::Make(Link::Type::OpenSettings);
        if (action == L"--quick") return Link::Make(Link::Type::OpenQuick);
        if (auto id = after(L"--open="))
        {
            auto message = Link::Make(Link::Type::OpenConversation);
            message.Set(L"id", *id);
            return message;
        }
        if (auto project = after(L"--use="))
        {
            auto message = Link::Make(Link::Type::OpenUse);
            message.Set(L"project", *project);
            return message;
        }
        return Link::Make(Link::Type::OpenMain);
    }

    void Host::Open(std::wstring const& action)
    {
        switch (m_uiState)
        {
        case UiState::Connected:
            AllowSetForegroundWindow(m_uiProcessId);
            Send(MessageFor(action));
            break;
        case UiState::Starting:
            m_pendingAction = action;
            break;
        case UiState::None:
            LaunchUi(action);
            break;
        }
    }

    void Host::LaunchUi(std::wstring const& action)
    {
        auto exe = Native::Shell::ExecutablePath();
        std::vector<std::wstring> arguments{
            L"--ui", action, L"--host=" + std::to_wstring(reinterpret_cast<UINT_PTR>(m_link->Hwnd())) };

        // What the host was started with that is really the window's business.
        for (auto name : { L"--theme", L"--lang", L"--text", L"--probe-chat", L"--probe-folder", L"--probe-say", L"--probe-words" })
            if (auto value = CommandLine::Value(name)) arguments.push_back(std::wstring(name) + L"=" + *value);
        if (CommandLine::Has(L"--probe-away")) arguments.push_back(L"--probe-away");
        auto command = Core::Process::CommandLine(exe, arguments);

        Trace::Log(L"ui: starting (" + action + L")");

        STARTUPINFOW startup{ sizeof(startup) };
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        {
            Trace::Log(L"ui: could not start (" + std::to_wstring(GetLastError()) + L")");
            return;
        }
        CloseHandle(process.hThread);

        // Ours to pass on: the click that asked for the window.
        AllowSetForegroundWindow(process.dwProcessId);

        m_uiProcess = process.hProcess;
        m_uiProcessId = process.dwProcessId;
        m_uiState = UiState::Starting;
        m_pendingAction.clear();

        // Its exit, however it comes, arrives on the thread pool and is
        // handed back to this thread.
        RegisterWaitForSingleObject(&m_uiWait, m_uiProcess, [](void* context, BOOLEAN)
        {
            auto self = static_cast<Host*>(context);
            self->m_dispatcher.TryEnqueue([self] { self->OnUiGone(); });
        }, this, INFINITE, WT_EXECUTEONLYONCE);
    }

    void Host::OnUiConnected(HWND hwnd)
    {
        DWORD processId = 0;
        GetWindowThreadProcessId(hwnd, &processId);
        if (processId != m_uiProcessId)
        {
            Trace::Log(L"ui: ignoring a UI this host did not start");
            return;
        }

        m_uiHwnd = hwnd;
        m_uiState = UiState::Connected;
        Trace::Log(L"ui: connected");

        auto state = Link::Make(Link::Type::State);
        state.Set(L"settings", m_settings.ToJson());
        Send(state);
        m_conversations->TellAll();
        if (m_shortcutTaken)
        {
            auto taken = Link::Make(Link::Type::ShortcutTaken);
            taken.Set(L"on", true);
            Send(taken);
        }

        if (!m_pendingAction.empty()) Open(std::exchange(m_pendingAction, {}));
    }

    void Host::OnUiGone()
    {
        DWORD code = 0;
        GetExitCodeProcess(m_uiProcess, &code);
        Trace::Log(L"ui: gone (" + std::to_wstring(code) + L")");

        UnregisterWaitEx(std::exchange(m_uiWait, nullptr), nullptr);
        CloseHandle(std::exchange(m_uiProcess, nullptr));
        m_uiProcessId = 0;
        m_uiHwnd = nullptr;
        m_uiState = UiState::None;
        if (m_conversations) m_conversations->NobodyLooks();

        // Asked for while the old one was on its way out.
        if (!m_pendingAction.empty()) LaunchUi(std::exchange(m_pendingAction, {}));
        // One that failed waits until it is asked for, and does not fail again and again.
        else if (!code) WaitForShortcut(std::chrono::seconds(2));
    }

    void Host::OnMessage(Link::Message const& message)
    {
        // Quitting.
        if (!m_conversations) return;
        auto type = Link::TypeOf(message);
        if (type == Link::Type::Hello)
        {
            auto hwnd = message.Find(L"hwnd");
            if (auto number = hwnd ? hwnd->AsNumber() : std::nullopt)
                OnUiConnected(reinterpret_cast<HWND>(static_cast<UINT_PTR>(*number)));
        }
        else if (type == Link::Type::SaveSettings)
        {
            auto settings = message.Find(L"settings");
            if (!settings) return;
            m_settings = Core::AppSettings::FromJson(*settings);
            if (!m_settings.Save()) Trace::Log(L"settings: could not be saved");
            m_conversations->SettingsChanged();
            Apply();
            LookSoon();
        }
        else if (type == Link::Type::TrustFolder)
        {
            auto folder = Core::Json::TextOf(message, L"folder");
            if (folder.empty() || m_settings.Trusts(folder)) return;
            m_settings.TrustedFolders.push_back(folder);
            KeepSettings();
        }
        else if (type == Link::Type::NewConversation)
        {
            NewConversation(Core::Json::TextOf(message, L"folder"), Core::Json::TextOf(message, L"agent"), !Core::Json::IsSet(message, L"quietly"), Core::Json::IsSet(message, L"keep"),
                            Core::Json::TextOf(message, L"terminal"));
        }
        else if (type == Link::Type::DeleteStored) DeleteStored();
        else if (m_conversations->Take(type, message)) return;
        else if (type == Link::Type::OpenMain)
        {
            Open(L"--main");
        }
        else if (type == Link::Type::OpenSettings) Open(L"--settings");
        else if (type == Link::Type::Quit)
        {
            Quit();
        }
    }

    void Host::KeepSettings()
    {
        if (!m_settings.Save()) Trace::Log(L"settings: could not be saved");
        auto settings = Link::Make(Link::Type::Settings);
        settings.Set(L"settings", m_settings.ToJson());
        Send(settings);
    }

    void Host::NewConversation(std::wstring folder, std::wstring const& agent, bool show, bool keep, std::wstring const& terminal)
    {
        if (!agent.empty() && m_settings.LastAgent != agent)
        {
            m_settings.LastAgent = agent;
            KeepSettings();
        }
        // Checked here, where agents are started, whoever asks.
        auto usable = [this](std::wstring const& each)
        {
            auto attributes = m_settings.Trusts(each) ? GetFileAttributesW(each.c_str()) : INVALID_FILE_ATTRIBUTES;
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
        };
        if (Core::Central::Is(folder)) Core::Central::Make();
        if (folder.empty())
        {
            auto const& recent = m_settings.RecentFolders;
            auto last = std::find_if(recent.begin(), recent.end(), usable);
            if (last == recent.end()) return;
            folder = *last;
        }
        else if (!usable(folder))
        {
            Trace::Log(L"conversation: the folder is not trusted, or not there");
            return;
        }
        if (m_settings.RecentFolders.empty() || m_settings.RecentFolders.front() != folder)
        {
            m_settings.Used(folder);
            KeepSettings();
        }
        if (keep) m_conversations->Keep(folder);
        // One chosen just now is kept, also when it has yet to be installed.
        m_conversations->New(folder, agent.empty() ? m_conversations->Preferred(m_settings.LastAgent) : agent, show, terminal);
    }

    void Host::Send(Link::Message const& message)
    {
        if (m_uiState == UiState::Connected) m_link->Post(m_uiHwnd, message);
    }

    // ----------------------------------------------------------- the taskbar

    void Host::TogglePanel()
    {
        if (!m_panel)
        {
            Panel::Actions actions;
            actions.OpenConversation = [this](std::wstring const& id) { Open(L"--open=" + id); };
            actions.Answer = [this](std::wstring const& id, std::wstring const& item, bool allow) { if (m_conversations) m_conversations->AnswerRequest(id, item, allow); };
            actions.OpenMain = [this] { Open(L"--main"); };
            actions.OpenSettings = [this] { Open(L"--settings"); };
            actions.Opening = [this] { if (m_conversations) FillPanel(m_conversations->Entries()); };
            m_panel = std::make_unique<Panel::Window>(std::move(actions));
        }
        m_panel->Toggle();
    }

    void Host::LookSoon()
    {
        if (std::exchange(m_looking, true)) return;
        m_dispatcher.TryEnqueue([this, alive = std::weak_ptr(m_alive)]
        {
            if (!alive.lock()) return;
            m_looking = false;
            Look();
        });
    }

    void Host::Look()
    {
        if (!m_conversations || !m_tray) return;
        auto entries = m_conversations->Entries();
        bool waits = std::any_of(entries.begin(), entries.end(), [](auto const& each) { return each.Is == Core::Ui::Entry::Kind::Waiting; });
        m_tray->SetBadge(waits, Core::Ui::TipOf(entries, Said));
        if (m_panel && m_panel->IsOpen()) FillPanel(entries);
        auto change = m_notices.Look(entries, m_settings.NotifyNeedsYou, m_settings.NotifyDone, Said);
        for (auto const& id : change.Remove) Native::Toasts::Remove(id);
        for (auto const& notice : change.Show) ShowNotice(notice);
        StayAwake();
    }

    void Host::FillPanel(std::vector<Core::Ui::Entry> const& entries)
    {
        Panel::Content content;
        for (auto const& each : entries) content.Lines.push_back({ each, Core::Ui::LineOf(each, Core::Time::Now(), Said, Strings::Language()) });
        m_panel->SetContent(std::move(content));
    }

    void Host::ShowNotice(Core::Ui::Notice const& notice)
    {
        std::vector<Native::Toasts::Button> buttons;
        // Never Allow: what is asked may not all be there to read.
        if (!notice.Item.empty())
        {
            buttons.push_back({ Strings::Get(L"PanelShow"), L"open" });
            if (notice.CanDeny) buttons.push_back({ Strings::Get(L"PageDeny"), L"deny" });
        }
        // On a thread of Windows' own.
        auto clicked = [this, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher, id = notice.Conversation, item = notice.Item](std::wstring const& what)
        {
            dispatcher.TryEnqueue([this, alive, id, item, what]
            {
                if (!alive.lock() || !m_conversations) return;
                if (what == L"deny") m_conversations->AnswerRequest(id, item, false);
                else Open(L"--open=" + id);
            });
        };
        Native::Toasts::Show({ notice.Title, notice.Line }, notice.Project, L"open", buttons, notice.Conversation, clicked);
    }

    void Host::WarnOfMemory(long long project, std::wstring const& name)
    {
        auto clicked = [this, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher, project](std::wstring const&)
        {
            dispatcher.TryEnqueue([this, alive, project] { if (alive.lock()) Open(L"--use=" + std::to_wstring(project)); });
        };
        Native::Toasts::Show({ Strings::Get(L"MemoryTitle"), Strings::Format(L"MemoryText", { name }) }, {}, L"open", { { Strings::Get(L"ResourceUse"), L"open" } }, MemoryTag, clicked);
    }

    void Host::Apply()
    {
        if (std::exchange(m_theme, m_settings.Theme) != m_settings.Theme)
        {
            Panel::Choose(Core::WindowsTheme::Read(m_theme));
            if (m_panel) m_panel->ApplyTheme();
        }
        auto wanted = Core::Shortcut::From(m_settings.QuickShortcut);
        if (wanted != m_shortcut || m_shortcutTaken)
        {
            if (m_shortcut && !m_shortcutTaken) UnregisterHotKey(m_tray->Hwnd(), ShortcutId);
            m_shortcut = wanted;
            bool taken = wanted && !RegisterHotKey(m_tray->Hwnd(), ShortcutId, wanted->Modifiers | MOD_NOREPEAT, wanted->Key);
            if (taken) Trace::Log(L"shortcut: taken by another program (" + std::to_wstring(GetLastError()) + L")");
            if (std::exchange(m_shortcutTaken, taken) != taken)
            {
                auto message = Link::Make(Link::Type::ShortcutTaken);
                message.Set(L"on", taken);
                Send(message);
            }
        }
        StayAwake();
    }

    void Host::StayAwake()
    {
        bool awake = m_settings.KeepAwake && m_conversations && m_conversations->AtWork();
        if (std::exchange(m_awake, awake) == awake) return;
        SetThreadExecutionState(ES_CONTINUOUS | (awake ? ES_SYSTEM_REQUIRED : 0));
        Trace::Log(awake ? L"power: the PC stays awake" : L"power: the PC may sleep");
    }

    // -------------------------------------------------------------- the end

    void Host::AskToQuit()
    {
        if (m_asking || !m_conversations) return;
        auto ends = m_conversations->WouldEnd();
        if (ends.empty()) return Quit();
        m_asking = true;
        std::wstring list;
        constexpr size_t Most = 8;
        for (size_t i = 0; i < ends.size() && i < Most; ++i) list += (list.empty() ? L"" : L"\n") + ends[i];
        if (ends.size() > Most) list += L"\n" + Strings::Format(L"QuitMore", { std::to_wstring(ends.size() - Most) });
        auto title = Strings::Get(L"QuitTitle"), text = Strings::Get(L"QuitText") + L"\n\n" + list, yes = Strings::Get(L"TrayQuit"), no = Strings::Get(L"Cancel");
        TASKDIALOG_BUTTON buttons[]{ { IDOK, yes.c_str() }, { IDCANCEL, no.c_str() } };
        TASKDIALOGCONFIG dialog{ sizeof(dialog) };
        dialog.hwndParent = m_tray->Hwnd();
        dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
        dialog.pszWindowTitle = L"Agentur";
        dialog.pszMainInstruction = title.c_str();
        dialog.pszContent = text.c_str();
        dialog.cButtons = ARRAYSIZE(buttons);
        dialog.pButtons = buttons;
        dialog.nDefaultButton = IDCANCEL;
        int chosen = IDCANCEL;
        SetForegroundWindow(m_tray->Hwnd());
        if (FAILED(TaskDialogIndirect(&dialog, &chosen, nullptr, nullptr))) chosen = IDOK;
        m_asking = false;
        // Asked to quit meanwhile, by another Agentur.
        if (chosen == IDOK && m_conversations) Quit();
    }

    void Host::Quit()
    {
        Trace::Log(L"quit");
        // The window is told, not waited for.
        Send(Link::Make(Link::Type::Quit));
        m_panel.reset();
        if (m_shortcut) UnregisterHotKey(m_tray->Hwnd(), ShortcutId);
        m_tray.reset();
        // With their agents, before the message loop ends.
        m_conversations.reset();
        PostQuitMessage(0);
    }
}
