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

    void MainWindow::ShowTerminal(std::wstring const& id)
    {
        // Gone meanwhile: its row, pressed, is not to stay marked.
        if (!TerminalStatus(id)) return Select();
        if (m_page == Shown::Terminal && m_terminal == id) return DrawTerminal();
        m_terminal = id;
        m_focusShell = true;
        m_ranHere = false;
        ShowPage(Shown::Terminal);
        DockTerminalChat();
        Select();
    }

    void MainWindow::NewTerminal(long long project)
    {
        // The host answers with all of them, and the new one, which is then shown.
        Ask(Link::Type::NewTerminal, { { L"project", static_cast<double>(project) } });
    }

    void MainWindow::DrawTerminal()
    {
        if (!m_list || m_page != Shown::Terminal) return;
        auto status = TerminalStatus(m_terminal);
        if (!status) return;
        // Only the terminal, without a title or buttons: its row on the left
        // names it, and its right-click menu opens and closes terminals.
        auto terminal = Value::MakeObject();
        terminal.Set(L"id", m_terminal);
        terminal.Set(L"label", Chat::Visible(TextOf(*status, L"name")));
        // The box stands for its prompt, which the page then does not show.
        terminal.Set(L"box", m_terminalPanel && TerminalChatPlace().Visibility() == Visibility::Visible && m_terminalPanel->Terminal == m_terminal);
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
        m_list->Show({}, view);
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
        bool shown = m_page == Shown::Terminal && m_services && TerminalStatus(m_terminal);
        auto chat = shown ? m_terminalChats.find(m_terminal) : m_terminalChats.end();
        // That of a closed terminal, whose id this one has now.
        if (chat != m_terminalChats.end() && TerminalUnder(chat->second) != m_terminal)
        {
            m_terminalChats.erase(chat);
            chat = m_terminalChats.end();
        }
        if (shown && chat == m_terminalChats.end())
        {
            // Made by the host, which answers with it (OnConversation).
            if (m_terminalChatAsked.insert(m_terminal).second)
                Ask(Link::Type::NewConversation, { { L"folder", FolderOfTerminal(m_terminal) }, { L"quietly", true }, { L"terminal", m_terminal } });
            shown = false;
        }
        if (!shown)
        {
            TerminalChatPlace().Visibility(Visibility::Collapsed);
            TerminalChatRow().Height(GridLengthHelper::FromPixels(0));
            return;
        }
        if (!m_terminalPanel)
        {
            m_terminalPanel = make_self<ChatPanel>();
            m_terminalPanel->Limits = [this](long long project) { LimitAsync(project); };
            m_terminalPanel->SetUp = [this] { ShowSettings(); };
            m_terminalPanel->Key = [this](std::wstring const& key) { DoKey(key); };
            m_terminalPanel->Tokens = [this] { DispatcherQueue().TryEnqueue([this] { if (m_terminalPanel) ShowTokens(m_terminalPanel->Id()); }); };
            m_terminalPanel->Grew = [this] { SizeTerminalChat(); };
            m_terminalPanel->ForShell = [this](std::wstring const& text) { return m_page == Shown::Terminal && ForShell(text); };
            m_terminalPanel->ToShell = [this](std::wstring const& text) { SayInTerminal(m_terminal, text); };
            m_terminalPanel->KeysToShell = [this](std::wstring const& keys) { Ask(Link::Type::TerminalInput, { { L"id", m_terminal }, { L"data", keys } }); };
            m_terminalPanel->Complete = [this](std::wstring const& text, int caret, std::wstring const& token)
            {
                Ask(Link::Type::TerminalComplete, { { L"id", m_terminal }, { L"token", token }, { L"text", text }, { L"caret", static_cast<double>(caret) } });
            };
            m_terminalPanel->Use(m_services);
            TerminalChatPlace().Child(*m_terminalPanel);
        }
        if (std::exchange(m_terminalPanel->Terminal, m_terminal) != m_terminal) m_terminalPanel->ForgetPast();
        if (m_terminalPanel->Id() != chat->second) m_terminalPanel->Show(chat->second, {}, false);
        TerminalChatPlace().Visibility(Visibility::Visible);
        SizeTerminalChat();
        DrawTerminal();
        TellShell();
    }

    void MainWindow::TellShell()
    {
        auto status = m_page == Shown::Terminal ? TerminalStatus(m_terminal) : nullptr;
        if (!status || !m_terminalPanel || m_terminalPanel->Terminal != m_terminal || TerminalChatPlace().Visibility() != Visibility::Visible) return;
        auto folder = TextOf(*status, L"folder");
        bool waits = IsSet(*status, L"waits");
        m_terminalPanel->SetShell(waits || !folder.empty(), waits, folder);
        auto told = std::exchange(m_shellTold, { m_terminal, waits });
        // The history has the last command now, also one that an agent ran.
        if (waits && told != m_shellTold) Ask(Link::Type::TerminalPast, { { L"id", m_terminal } });
        if (waits && std::exchange(m_focusShell, false)) m_terminalPanel->FocusComposer();
        if (waits || !std::exchange(m_ranHere, false)) return;
        // What goes on may ask for something, and gets the keys, unless the
        // user has begun to write to the agent.
        if (!m_toProgram)
        {
            m_toProgram = DispatcherQueue().CreateTimer();
            m_toProgram.Interval(std::chrono::milliseconds(700));
            m_toProgram.IsRepeating(false);
            m_toProgram.Tick([this](auto&&, auto&&)
            {
                auto status = m_page == Shown::Terminal ? TerminalStatus(m_terminal) : nullptr;
                if (status && !IsSet(*status, L"waits") && m_list && m_terminalPanel && m_terminalPanel->IdleHere()) m_list->FocusPage();
            });
        }
        m_toProgram.Stop();
        m_toProgram.Start();
    }

    void MainWindow::OnTerminalAnswer(Value const& answer)
    {
        if (!m_terminalPanel || m_page != Shown::Terminal || TextOf(answer, L"id") != m_terminal || m_terminalPanel->Terminal != m_terminal) return;
        if (TextOf(answer, L"what") == L"completed") return m_terminalPanel->Completed(answer);
        std::vector<std::wstring> history;
        if (auto all = answer.Find(L"history"))
            for (auto const& each : all->Items()) history.push_back(each.AsString().value_or(L""));
        m_shellNames.clear();
        if (auto names = answer.Find(L"names"))
            for (auto const& each : names->Items())
            {
                auto name = each.AsString().value_or(L"");
                for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
                m_shellNames.insert(name);
            }
        // One may have been installed by what ran.
        m_programs.clear();
        m_terminalPanel->SetHistory(std::move(history));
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
        return std::count_if(m_services->Terminals.begin(), m_services->Terminals.end(), [&](auto const& each) { return NumberOf(each, L"project") == NumberOf(status, L"project"); }) < static_cast<long long>(Core::Terminal::Most);
    }

    bool MainWindow::ForShell(std::wstring const& text)
    {
        auto status = TerminalStatus(m_terminal);
        if (!status) return false;
        // While something runs, the words are for the agent; with "!" they
        // are typed to it. One of the Command Prompt's own runs beside it.
        if (!TextOf(*status, L"folder").empty() && !IsSet(*status, L"waits"))
            return text.starts_with(L"!") ? text.size() > 1 : Core::Terminal::RunsAnywhere(text) && (!TerminalBeside(*status).empty() || TerminalFits(*status));
        return Core::Terminal::LooksLikeCommand(text, [this](std::wstring const& name)
        {
            if (m_shellNames.contains(name)) return true;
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
        if (!m_terminalPanel || TerminalChatPlace().Visibility() != Visibility::Visible) return;
        // Only its box, and a line of what the agent says; the conversation
        // too when it is opened or something is asked in it.
        auto whole = ListArea().ActualHeight();
        double height = m_terminalPanel->Folded() ? m_terminalPanel->BoxHeight() + 24 : (std::max)(240.0, whole * 0.45);
        // A line between what the shell wrote and what the agent says.
        TerminalChatPlace().BorderThickness(Thickness{ 0, m_terminalPanel->Folded() ? 0.0 : 1.0, 0, 0 });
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
        m_ranHere = true;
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
        auto text = Strings::Format(L"TerminalFixAsk", { TextOf(*status, L"name"), std::to_wstring(static_cast<long long>(NumberOf(*last, L"exit"))),
                                                         TextOf(*last, L"folder") }) +
                    L"\n\n```\n" + TextOf(*last, L"command") + L"\n```\n\n" + (output.empty() ? std::wstring() : L"```\n" + output + L"\n```\n");
        auto chat = m_terminalChats.find(id);
        if (chat == m_terminalChats.end())
        {
            // Said once the host has made it.
            m_terminalSayLater[id] = text;
            DockTerminalChat();
            return;
        }
        Ask(Link::Type::Say, { { L"id", chat->second }, { L"text", text }, { L"files", Value::MakeArray() } });
    }
}
