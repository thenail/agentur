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

    void MainWindow::ShowTerminal(std::wstring const& id)
    {
        // Gone meanwhile: its row, pressed, is not to stay marked.
        if (!TerminalStatus(id)) return Select();
        if (m_page == Shown::Terminal && m_terminal == id) return DrawTerminal();
        m_terminal = id;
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
        // Its last command failed, as its shell told: it can be fixed with the
        // agent of its conversation. Not while it runs again.
        if (auto last = status->Find(L"last"); last && NumberOf(*last, L"exit") != 0 && !IsSet(*status, L"busy"))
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
            m_terminalPanel->ToTerminal = [this](std::wstring const& text) { return m_page == Shown::Terminal && Core::Terminal::LooksLikeCommand(text) && (SayInTerminal(m_terminal, text), true); };
            m_terminalPanel->Use(m_services);
            m_terminalPanel->SetCalm(true);
            TerminalChatPlace().Child(*m_terminalPanel);
        }
        m_terminalPanel->Terminal = m_terminal;
        if (m_terminalPanel->Id() != chat->second) m_terminalPanel->Show(chat->second, {}, false);
        TerminalChatPlace().Visibility(Visibility::Visible);
        SizeTerminalChat();
    }

    void MainWindow::SizeTerminalChat()
    {
        if (!m_terminalPanel || TerminalChatPlace().Visibility() != Visibility::Visible) return;
        // Only its box until something is said; then the replies too, below
        // the terminal, which keeps the most.
        auto whole = ListArea().ActualHeight();
        double height = m_terminalPanel->Empty() ? m_terminalPanel->BoxHeight() + 24 : (std::max)(240.0, whole * 0.45);
        TerminalChatRow().Height(GridLengthHelper::FromPixels((std::min)(height, (std::max)(0.0, whole - 120))));
    }

    void MainWindow::SayInTerminal(std::wstring const& id, std::wstring const& text)
    {
        // "!" before it: for the shell, also when it reads like words.
        auto command = text.starts_with(L"!") ? text.substr(1) : text;
        Ask(Link::Type::TerminalInput, { { L"id", id }, { L"data", command + L"\r" } });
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
