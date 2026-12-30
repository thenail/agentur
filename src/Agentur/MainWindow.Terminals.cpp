#include "pch.h"
#include "MainWindow.xaml.h"
#include "Chat/Words.h"
#include "Link.h"
#include "Strings.h"

// A project's terminals (DESIGN.md section 8, "Terminals"): the page of one,
// with xterm.js in it. The host runs the shell; the window only shows what it
// writes and passes on the keys.

using namespace winrt;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Chat = ::Agentur::Core::Chat;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;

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
        auto buttons = Value::MakeArray();
        auto button = [&](wchar_t const* key, wchar_t const* text)
        {
            auto one = Value::MakeObject();
            one.Set(L"key", key);
            one.Set(L"text", Strings::Get(text));
            buttons.Append(one);
        };
        button(L"new", L"TerminalNew");
        button(L"close", L"TerminalClose");

        auto name = TextOf(*status, L"name");
        auto terminal = Value::MakeObject();
        terminal.Set(L"id", m_terminal);
        terminal.Set(L"label", name);
        terminal.Set(L"buttons", buttons);
        auto view = Value::MakeObject();
        view.Set(L"terminal", terminal);
        // Its name, and the project's after it.
        auto project = status->Find(L"project");
        auto id = project ? static_cast<long long>(project->AsNumber().value_or(0)) : 0;
        auto of = std::find_if(m_services->Projects.begin(), m_services->Projects.end(), [&](auto const& each) { return each.Id == id; });
        auto folder = of == m_services->Projects.end() ? std::wstring() : of->Folder.substr(of->Folder.find_last_of(L"\\/") + 1);
        m_list->Show(Chat::Visible(folder.empty() ? name : name + L" \x2013 " + folder), view);
    }

    void MainWindow::DoTerminal(std::wstring const& what, std::wstring const& id)
    {
        auto status = TerminalStatus(id);
        if (!status) return;
        if (what == L"close") return Ask(Link::Type::CloseTerminal, { { L"id", id } });
        if (what == L"new")
        {
            auto project = status->Find(L"project");
            NewTerminal(project ? static_cast<long long>(project->AsNumber().value_or(0)) : 0);
        }
    }
}
