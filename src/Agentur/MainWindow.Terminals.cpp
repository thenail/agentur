#include "pch.h"
#include "MainWindow.xaml.h"
#include "Chat/Words.h"
#include "Link.h"
#include "Strings.h"
#include "Terminal/Terminal.h"

// A project's terminals (DESIGN.md section 8, "Terminals"): the page of one,
// with xterm.js in it. The host runs the shell; the window only shows what it
// writes and passes on the keys.

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Chat = ::Agentur::Core::Chat;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Core = ::Agentur::Core;

namespace
{
    double NumberOf(Value const& value, wchar_t const* name)
    {
        auto found = value.Find(name);
        return found ? found->AsNumber().value_or(0) : 0;
    }
}

namespace winrt::Agentur::implementation
{
    Value const* MainWindow::TerminalStatus(std::wstring const& id) const
    {
        if (!m_services || id.empty()) return nullptr;
        for (auto const& each : m_services->Terminals)
            if (TextOf(each, L"id") == id) return &each;
        return nullptr;
    }

    std::wstring MainWindow::TerminalUnder(std::wstring const& conversation) const
    {
        auto status = Status(conversation);
        auto terminal = status ? TextOf(*status, L"terminal") : std::wstring();
        return TerminalStatus(terminal) ? terminal : std::wstring();
    }

    std::shared_ptr<MainWindow::ShellView> MainWindow::ShellOf(std::wstring const& id) const
    {
        if (id.empty()) return nullptr;
        if (m_page == Shown::Terminal && m_shell->Id == id) return m_shell;
        auto found = std::find_if(m_boardShells.begin(), m_boardShells.end(), [&](auto const& each) { return each->Id == id; });
        return found == m_boardShells.end() ? nullptr : *found;
    }

    bool MainWindow::OnShow(ShellView const& shell)
    {
        if (!shell.Panel || shell.Panel->Terminal != shell.Id) return false;
        return shell.Board ? !shell.Panel->Id().empty() : m_page == Shown::Terminal && TerminalChatPlace().Visibility() == Visibility::Visible;
    }

    void MainWindow::HearShellPage(std::shared_ptr<ShellView> const& shell)
    {
        auto weak = std::weak_ptr(shell);
        // Keys, and the size it is drawn at, for the console it runs in.
        shell->List->Terminal = [this, weak](std::wstring const& type, Value const& message)
        {
            auto shell = weak.lock();
            if (!shell) return;
            if (type == L"terminalInput") Ask(Link::Type::TerminalInput, { { L"id", shell->Id }, { L"data", TextOf(message, L"data") } });
            // Its prompt is the box under it.
            else if (type == L"terminalTyped" || type == L"terminalIdle")
                DispatcherQueue().TryEnqueue([this, weak, data = TextOf(message, L"data")] { if (auto shell = weak.lock(); shell && OnShow(*shell)) shell->Panel->TypeHere(data); });
            else Ask(Link::Type::TerminalSize, { { L"id", shell->Id }, { L"columns", NumberOf(message, L"columns") }, { L"rows", NumberOf(message, L"rows") } });
        };
        // "Fix with AI" under a command that failed.
        shell->List->Button = [this, weak](std::wstring const& key)
        {
            if (auto shell = weak.lock(); shell && key.starts_with(L"fix ")) DispatcherQueue().TryEnqueue([this, id = shell->Id] { FixInTerminal(id); });
        };
        // All that it has kept, once the page can take it, and then what comes.
        shell->List->Ready = [this, weak]
        {
            auto shell = weak.lock();
            if (!shell) return;
            shell->Watched = true;
            Ask(Link::Type::WatchTerminal, { { L"id", shell->Id }, { L"on", true } });
        };
    }

    void MainWindow::HearShellBox(std::shared_ptr<ShellView> const& shell)
    {
        auto weak = std::weak_ptr(shell);
        auto panel = shell->Panel;
        panel->ForShell = [this, weak](std::wstring const& text) { auto shell = weak.lock(); return shell && OnShow(*shell) && ForShell(*shell, text); };
        panel->ToShell = [this, weak](std::wstring const& text) { if (auto shell = weak.lock()) SayInTerminal(shell->Id, text); };
        panel->KeysToShell = [this, weak](std::wstring const& keys) { if (auto shell = weak.lock()) Ask(Link::Type::TerminalInput, { { L"id", shell->Id }, { L"data", keys } }); };
        panel->Complete = [this, weak](std::wstring const& text, int caret, std::wstring const& token)
        {
            if (auto shell = weak.lock()) Ask(Link::Type::TerminalComplete, { { L"id", shell->Id }, { L"token", token }, { L"text", text }, { L"caret", static_cast<double>(caret) } });
        };
    }

    void MainWindow::Unwatch(ShellView& shell)
    {
        if (std::exchange(shell.Watched, false) && m_services) Ask(Link::Type::WatchTerminal, { { L"id", shell.Id }, { L"on", false } });
    }

    bool MainWindow::ShellChat(ShellView const& shell, std::wstring& chat)
    {
        auto found = m_terminalChats.find(shell.Id);
        // That of a closed terminal, whose id this one has now.
        if (found != m_terminalChats.end() && TerminalUnder(found->second) != shell.Id)
        {
            m_terminalChats.erase(found);
            found = m_terminalChats.end();
        }
        if (found == m_terminalChats.end())
        {
            // Made by the host, which answers with it (OnConversation).
            if (m_terminalChatAsked.insert(shell.Id).second)
                Ask(Link::Type::NewConversation, { { L"folder", FolderOfTerminal(shell.Id) }, { L"quietly", true }, { L"terminal", shell.Id } });
            return false;
        }
        chat = found->second;
        return true;
    }

    void MainWindow::ShowBoardShell(ShellView& shell)
    {
        std::wstring chat;
        if (ShellChat(shell, chat) && shell.Panel->Id() != chat) shell.Panel->Show(chat, {}, false);
        shell.Panel->ShowTitle();
        DrawTerminal(shell);
        TellShell(shell);
    }

    void MainWindow::FollowBoardShells()
    {
        for (auto const& shell : std::vector(m_boardShells))
        {
            auto status = TerminalStatus(shell->Id);
            bool open = status && IsSet(*status, L"open");
            // One that is gone, whose shell has ended or that was hidden leaves the board.
            if (!status || (std::exchange(shell->Open, open) && !open) || IsSet(*status, L"hidden"))
            {
                if (auto at = PanelOf(shell->Id)) ClosePanel(*at);
            }
            else ShowBoardShell(*shell);
        }
    }

    void MainWindow::ShowTerminal(std::wstring const& id)
    {
        // Gone meanwhile: its row, pressed, is not to stay marked.
        if (!TerminalStatus(id)) return Select();
        if (auto there = PanelOf(id))
        {
            // It is on the board: that chat is in use, as a conversation's is.
            if (m_page != Shown::Chat) ShowPage(Shown::Chat, id);
            m_active = *there;
            ChatsChanged();
            Select();
            DrawSoon();
            Arrange();
            return Panel()->FocusComposer();
        }
        if (m_page == Shown::Terminal && m_shell->Id == id) return DrawTerminal(*m_shell);
        m_shell->Id = id;
        // One without a shell gets it now (Terminals::Start).
        m_shell->Open = IsSet(*TerminalStatus(id), L"open");
        m_shell->Focus = true;
        m_shell->Ran = false;
        ShowPage(Shown::Terminal);
        DockTerminalChat();
        Select();
    }

    void MainWindow::NewTerminal(long long project)
    {
        // The host answers with all of them, and the new one, which is then shown.
        Ask(Link::Type::NewTerminal, { { L"project", static_cast<double>(project) } });
    }

    void MainWindow::DrawTerminal(ShellView& shell)
    {
        if (!shell.List || (!shell.Board && m_page != Shown::Terminal)) return;
        auto status = TerminalStatus(shell.Id);
        if (!status) return;
        // Only the terminal, without a title or buttons: its row on the left
        // names it, and its right-click menu opens and closes terminals.
        auto terminal = Value::MakeObject();
        terminal.Set(L"id", shell.Id);
        terminal.Set(L"label", Chat::Visible(TextOf(*status, L"name")));
        // The box stands for its prompt, which the page then does not show.
        terminal.Set(L"box", OnShow(shell));
        // Its last command failed, as its shell told: it can be fixed with the
        // agent of its conversation. Not while it runs again, nor when it was
        // stopped with Ctrl+C, which is what somebody wanted.
        if (auto last = status->Find(L"last"); last && Core::Terminal::WentWrong(static_cast<int>(NumberOf(*last, L"exit"))) && !IsSet(*status, L"busy"))
        {
            auto failed = Value::MakeObject();
            auto command = TextOf(*last, L"command");
            if (command.size() > 80) command = command.substr(0, 79) + L"…";
            failed.Set(L"text", Strings::Format(L"TerminalExitCode", { Chat::Visible(command), std::to_wstring(static_cast<long long>(NumberOf(*last, L"exit"))) }));
            failed.Set(L"fix", Strings::Get(L"TerminalFix"));
            failed.Set(L"note", Strings::Get(L"TerminalFixNote"));
            failed.Set(L"key", L"fix " + std::to_wstring(static_cast<long long>(NumberOf(*last, L"number"))));
            terminal.Set(L"failed", failed);
        }
        auto view = Value::MakeObject();
        view.Set(L"terminal", terminal);
        shell.List->Show({}, view);
    }

    void MainWindow::CloseTerminal(std::wstring const& id)
    {
        if (TerminalStatus(id)) Ask(Link::Type::CloseTerminal, { { L"id", id } });
    }

    std::wstring MainWindow::FolderOfTerminal(std::wstring const& id) const
    {
        auto status = TerminalStatus(id);
        auto project = status ? static_cast<long long>(NumberOf(*status, L"project")) : 0;
        if (!m_services) return {};
        auto of = std::find_if(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == project; });
        return of == m_services->Projects.end() ? std::wstring() : of->Folder;
    }

    void MainWindow::DockTerminalChat()
    {
        bool shown = m_page == Shown::Terminal && m_services && TerminalStatus(m_shell->Id);
        std::wstring chat;
        shown = shown && ShellChat(*m_shell, chat);
        if (!shown)
        {
            TerminalChatPlace().Visibility(Visibility::Collapsed);
            TerminalChatRow().Height(GridLengthHelper::FromPixels(0));
            return;
        }
        if (!m_shell->Panel)
        {
            auto panel = m_shell->Panel = make_self<ChatPanel>();
            panel->Limits = [this](long long project) { LimitAsync(project); };
            panel->SetUp = [this] { ShowSettings(); };
            panel->Key = [this](std::wstring const& key) { DoKey(key); };
            panel->Tokens = [this] { DispatcherQueue().TryEnqueue([this] { ShowTokens(m_shell->Panel->Id()); }); };
            panel->Grew = [this] { SizeTerminalChat(); };
            HearShellBox(m_shell);
            panel->Use(m_services);
            TerminalChatPlace().Child(*panel);
        }
        if (std::exchange(m_shell->Panel->Terminal, m_shell->Id) != m_shell->Id) m_shell->Panel->ForgetPast();
        if (m_shell->Panel->Id() != chat) m_shell->Panel->Show(chat, {}, false);
        TerminalChatPlace().Visibility(Visibility::Visible);
        SizeTerminalChat();
        DrawTerminal(*m_shell);
        TellShell(*m_shell);
    }

    void MainWindow::TellShell(ShellView& shell)
    {
        auto status = OnShow(shell) ? TerminalStatus(shell.Id) : nullptr;
        if (!status) return;
        auto folder = TextOf(*status, L"folder");
        bool waits = IsSet(*status, L"waits");
        shell.Panel->SetShell(waits || !folder.empty(), waits, folder);
        auto told = std::exchange(shell.Told, { shell.Id, waits });
        // The history has the last command now, also one that an agent ran.
        if (waits && told != shell.Told) Ask(Link::Type::TerminalPast, { { L"id", shell.Id } });
        if (waits && std::exchange(shell.Focus, false)) shell.Panel->FocusComposer();
        if (waits || !std::exchange(shell.Ran, false)) return;
        // What goes on may ask for something, and gets the keys, unless the
        // user has begun to write to the agent.
        if (!shell.ToProgram)
        {
            shell.ToProgram = DispatcherQueue().CreateTimer();
            shell.ToProgram.Interval(std::chrono::milliseconds(700));
            shell.ToProgram.IsRepeating(false);
            shell.ToProgram.Tick([this, weak = std::weak_ptr(shell.Board ? ShellOf(shell.Id) : m_shell)](auto&&, auto&&)
            {
                auto shell = weak.lock();
                auto status = shell && OnShow(*shell) ? TerminalStatus(shell->Id) : nullptr;
                if (status && !IsSet(*status, L"waits") && shell->List && shell->Panel->IdleHere()) shell->List->FocusPage();
            });
        }
        shell.ToProgram.Stop();
        shell.ToProgram.Start();
    }

    void MainWindow::OnTerminalAnswer(Value const& answer)
    {
        auto shell = ShellOf(TextOf(answer, L"id"));
        if (!shell || !OnShow(*shell)) return;
        if (TextOf(answer, L"what") == L"completed") return shell->Panel->Completed(answer);
        std::vector<std::wstring> history;
        if (auto all = answer.Find(L"history"))
            for (auto const& each : all->Items()) history.push_back(each.AsString().value_or(L""));
        shell->Names.clear();
        if (auto names = answer.Find(L"names"))
            for (auto const& each : names->Items())
            {
                auto name = each.AsString().value_or(L"");
                for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
                shell->Names.insert(name);
            }
        // One may have been installed by what ran.
        m_programs.clear();
        shell->Panel->SetHistory(std::move(history));
    }

    std::wstring MainWindow::TerminalBeside(Value const& status) const
    {
        for (auto const& each : m_services->Terminals)
            if (NumberOf(each, L"project") == NumberOf(status, L"project") && IsSet(each, L"waits") && !IsSet(each, L"busy") &&
                _wcsicmp(TextOf(each, L"folder").c_str(), TextOf(status, L"folder").c_str()) == 0) return TextOf(each, L"id");
        return {};
    }

    bool MainWindow::TerminalFits(Value const& status) const
    {
        return std::count_if(m_services->Terminals.begin(), m_services->Terminals.end(), [&](auto const& each) { return IsSet(each, L"open") && NumberOf(each, L"project") == NumberOf(status, L"project"); }) < static_cast<long long>(Core::Terminal::Most);
    }

    bool MainWindow::ForShell(ShellView const& shell, std::wstring const& text)
    {
        auto status = TerminalStatus(shell.Id);
        if (!status) return false;
        // While something runs, the words are for the agent; with "!" they
        // are typed to it. One of the Command Prompt's own runs beside it.
        if (!TextOf(*status, L"folder").empty() && !IsSet(*status, L"waits"))
            return text.starts_with(L"!") ? text.size() > 1 : Core::Terminal::RunsAnywhere(text) && (!TerminalBeside(*status).empty() || TerminalFits(*status));
        return Core::Terminal::LooksLikeCommand(text, [this, &shell](std::wstring const& name)
        {
            if (shell.Names.contains(name)) return true;
            if (name.size() > 60 || name.find_first_of(L"\"<>|:*?") != std::wstring::npos) return false;
            auto [found, fresh] = m_programs.try_emplace(name, false);
            if (fresh)
                for (auto ending : { L".exe", L".cmd", L".bat", L".ps1" })
                    if (SearchPathW(nullptr, name.c_str(), ending, 0, nullptr, nullptr)) found->second = true;
            return found->second;
        });
    }

    void MainWindow::SizeTerminalChat()
    {
        if (!m_shell->Panel || TerminalChatPlace().Visibility() != Visibility::Visible) return;
        // Only its box, and a line of what the agent says; the conversation
        // too when it is opened or something is asked in it.
        auto whole = ListArea().ActualHeight();
        double height = m_shell->Panel->Folded() ? m_shell->Panel->BoxHeight() + 24 : (std::max)(240.0, whole * 0.45);
        // A line between what the shell wrote and what the agent says.
        TerminalChatPlace().BorderThickness(Thickness{ 0, m_shell->Panel->Folded() ? 0.0 : 1.0, 0, 0 });
        TerminalChatRow().Height(GridLengthHelper::FromPixels((std::min)(height, (std::max)(0.0, whole - 120))));
    }

    void MainWindow::SayInTerminal(std::wstring const& id, std::wstring const& text)
    {
        // "!" before it: for the shell, also when it reads like words.
        bool plainly = text.starts_with(L"!");
        auto command = plainly ? text.substr(1) : text;
        auto status = TerminalStatus(id);
        // One that tells its folder is PowerShell (Core::Terminal::Integration).
        auto folder = status ? TextOf(*status, L"folder") : std::wstring();
        bool waits = status && IsSet(*status, L"waits");
        if (!folder.empty() && (waits || !plainly)) command = Core::Terminal::ForPowerShell(command);
        if (!folder.empty() && !waits && !plainly)
        {
            // Something runs here: in one that waits in the same folder, or a new one.
            if (auto beside = TerminalBeside(*status); !beside.empty())
            {
                Ask(Link::Type::TerminalRun, { { L"id", beside }, { L"text", command } });
                // Once the box is done with what was written in it.
                DispatcherQueue().TryEnqueue([strong = get_strong(), beside] { strong->ShowTerminal(beside); });
                return;
            }
            if (_wcsicmp(folder.c_str(), FolderOfTerminal(id).c_str()) != 0)
            {
                std::wstring quoted;
                for (auto c : folder) quoted += c == L'\'' ? std::wstring(L"''") : std::wstring(1, c);
                command = L"cd '" + quoted + L"'; " + command;
            }
            Ask(Link::Type::NewTerminal, { { L"project", NumberOf(*status, L"project") }, { L"text", command } });
            return;
        }
        if (auto shell = ShellOf(id)) shell->Ran = true;
        Ask(Link::Type::TerminalRun, { { L"id", id }, { L"text", command } });
    }

    void MainWindow::FixInTerminal(std::wstring const& id)
    {
        auto status = TerminalStatus(id);
        auto last = status ? status->Find(L"last") : nullptr;
        if (!last) return;
        auto output = TextOf(*last, L"output");
        // The end of it, where the error mostly is.
        constexpr size_t most = 6000;
        if (output.size() > most) output = L"…\n" + output.substr(output.size() - most);
        auto text = Strings::Format(L"TerminalFixAsk", { TextOf(*status, L"called"), std::to_wstring(static_cast<long long>(NumberOf(*last, L"exit"))),
                                                         TextOf(*last, L"folder") }) +
                    L"\n\n```\n" + TextOf(*last, L"command") + L"\n```\n\n" + (output.empty() ? std::wstring() : L"```\n" + output + L"\n```\n");
        auto chat = m_terminalChats.find(id);
        if (std::wstring chatId; chat == m_terminalChats.end())
        {
            // Said once the host has made it.
            m_terminalSayLater[id] = text;
            if (auto shell = ShellOf(id)) ShellChat(*shell, chatId);
            return;
        }
        Ask(Link::Type::Say, { { L"id", chat->second }, { L"text", text }, { L"files", Value::MakeArray() } });
    }
}
