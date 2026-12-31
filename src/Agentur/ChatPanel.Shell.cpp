#include "pch.h"
#include "ChatPanel.xaml.h"
#include "Lines.h"
#include "Strings.h"
#include "Terminal/Terminal.h"

// The message box under a terminal (DESIGN.md section 8, "AI under the
// terminal"): the only place to type while its shell waits, so it has what the
// shell's prompt has. Tab completes as PowerShell does, Up and Down go through
// its history, and the rest of an earlier command stands grey after the words.

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
using Windows::System::VirtualKey;
namespace Core = ::Agentur::Core;
namespace Strings = ::Agentur::Strings;

namespace winrt::Agentur::implementation
{
    namespace
    {
        size_t NumberIn(Value const& value, wchar_t const* name)
        {
            auto found = value.Find(name);
            return found ? static_cast<size_t>((std::max)(0.0, found->AsNumber().value_or(0))) : 0;
        }

        wchar_t const* GlyphOf(std::wstring const& kind)
        {
            return kind == L"Command" ? L"\xE756" : kind == L"ProviderContainer" ? L"\xE8B7" : kind == L"ProviderItem" ? L"\xE8A5" : L"\xE943";
        }

        /// Its first line with words, and no more of it than fits.
        std::wstring FirstLine(std::wstring const& text)
        {
            auto from = text.find_first_not_of(L" \t\r\n");
            if (from == std::wstring::npos) return {};
            return text.substr(from, (std::min)(text.find_first_of(L"\r\n", from), from + 200) - from);
        }
    }

    void ChatPanel::Put(std::wstring const& text, size_t caret)
    {
        // From several lines to none, WinUI draws the caret as a dot until
        // something is written; from one line it is right.
        if (text.empty() && !Composer().Text().empty())
        {
            Composer().Text(L" ");
            Composer().UpdateLayout();
        }
        Composer().Text(text);
        Composer().SelectionStart(static_cast<int>(caret));
    }

    void ChatPanel::SetShell(bool tells, bool waits, std::wstring const& folder)
    {
        if (tells == m_shellTells && waits == m_shellWaits && folder == m_shellFolder && (ShellLine().Visibility() == Visibility::Visible) == tells) return;
        m_shellTells = tells;
        m_shellWaits = waits;
        m_shellFolder = folder;
        if (!waits && m_completing) HideSuggestions();
        ShowOffer();
        ShowShell();
        ShowGhost();
    }

    void ChatPanel::SetHistory(std::vector<std::wstring> history)
    {
        m_history = std::move(history);
        // What was said to the agent is in Up as well; the commands are in both.
        std::erase_if(m_said, [&](auto const& each) { return std::find(m_history.begin(), m_history.end(), each) != m_history.end(); });
        m_past = m_history;
        m_past.insert(m_past.end(), m_said.begin(), m_said.end());
        m_recall = 0;
        ShowGhost();
    }

    void ChatPanel::Remember(std::wstring const& text)
    {
        if (text.empty()) return;
        // As the shell's history has it, without "!".
        auto plain = text.size() > 1 && text.front() == L'!' ? text.substr(1) : text;
        for (auto all : { &m_said, &m_past })
        {
            std::erase(*all, plain);
            all->push_back(plain);
        }
        m_recall = 0;
    }

    bool ChatPanel::IsForShell(std::wstring const& text) const
    {
        if (!ForShell || text.empty()) return false;
        if (ForShell(text)) return true;
        // One of several lines, brought back from its history.
        return m_shellWaits && text.find(L'\n') != std::wstring::npos && std::find(m_history.begin(), m_history.end(), text) != m_history.end();
    }

    void ChatPanel::ShowShell()
    {
        ShellLine().Visibility(!Terminal.empty() && m_shellTells ? Visibility::Visible : Visibility::Collapsed);
        if (Terminal.empty() || !m_shellTells) return;
        ShellFolder().Text(m_shellFolder);
        std::wstring text(Composer().Text());
        std::replace(text.begin(), text.end(), L'\r', L'\n');
        Core::TrimEnd(text);
        auto goes = text.empty() ? std::wstring() : IsForShell(text) ? Strings::Get(L"TerminalToShell") : Strings::Format(L"TerminalToAgent", { Who().Names.Agent });
        if (ShellGoes().Text() != goes) ShellGoes().Text(goes);
    }

    void ChatPanel::OnTalk(IInspectable const&, RoutedEventArgs const&)
    {
        m_talk = !m_talk;
        ShowSays();
        FocusComposer();
    }

    void ChatPanel::ShowSays()
    {
        if (Terminal.empty()) return;
        bool folded = Folded();
        if (Running()) m_quiet.erase(Terminal);
        std::wstring asked, text;
        if (folded && !m_quiet.contains(Terminal))
        {
            std::wstring said;
            for (auto id = m_order.rbegin(); id != m_order.rend(); ++id)
            {
                auto const& item = m_items[*id];
                if (!item.Parent.empty()) continue;
                if (item.Kind == Core::Chat::Kind::User)
                {
                    asked = Core::Terminal::Said(item.Text);
                    break;
                }
                if (said.empty() && (item.Kind == Core::Chat::Kind::Answer || item.Kind == Core::Chat::Kind::Notice)) said = Core::Terminal::Said(item.Text);
            }
            auto status = Status();
            if (Running() || m_state == L"starting")
            {
                text = status ? TextOf(*status, L"doing") : std::wstring();
                if (text.empty()) text = Strings::Get(m_state == L"queued" ? L"StateQueued" : L"StateWorking");
            }
            else text = said;
            if (text.empty() && status && IsSet(*status, L"failed")) text = Strings::Get(L"StateFailed");
        }
        if (SaysText().Text() != text) SaysText().Text(text);
        SaysText().Visibility(text.empty() ? Visibility::Collapsed : Visibility::Visible);
        if (AskedText().Text() != asked) AskedText().Text(asked);
        AskedText().Visibility(asked.empty() ? Visibility::Collapsed : Visibility::Visible);
        auto shown = text.empty() && asked.empty() ? Visibility::Collapsed : Visibility::Visible;
        bool changed = Says().Visibility() != shown || std::exchange(m_folded, folded) != static_cast<int>(folded);
        Says().Visibility(shown);
        Says().MaxWidth(Box().MaxWidth());
        // The page and what stands on the box in it; it goes on behind.
        Page().Visibility(folded ? Visibility::Collapsed : Visibility::Visible);
        TalkButton().Visibility(Empty() || m_state == L"waiting" ? Visibility::Collapsed : Visibility::Visible);
        TalkIcon().Glyph(m_talk ? L"\xE70D" : L"\xE70E");
        auto name = Strings::Get(m_talk ? L"TerminalTalkHide" : L"TerminalTalkShow");
        Controls::ToolTipService::SetToolTip(TalkButton(), box_value(name));
        Automation::AutomationProperties::SetName(TalkButton(), name);
        ShowJoin();
        if (changed && Grew) Grew();
    }

    void ChatPanel::ShowGhost()
    {
        m_ghost.clear();
        std::wstring text(Composer().Text());
        auto caret = static_cast<size_t>(Composer().SelectionStart());
        if (!Terminal.empty() && m_shellWaits && !text.empty() && caret == text.size() && !Composer().SelectionLength() && text.find(L'\r') == std::wstring::npos)
            m_ghost = Core::Terminal::Suggestion(m_past, text);
        if (m_ghost.empty())
        {
            Ghost().Visibility(Visibility::Collapsed);
            return;
        }
        // Right after the last character, wherever the box has drawn it: told
        // from where its text begins, inside the padding.
        auto edge = Composer().Padding();
        auto at = Composer().GetRectFromCharacterIndex(static_cast<int>(text.size()) - 1, true);
        auto rest = m_ghost.substr(text.size());
        if (auto line = rest.find(L'\n'); line != std::wstring::npos) rest = rest.substr(0, line) + L" …";
        Ghost().FontSize(Composer().FontSize());
        Ghost().Text(rest);
        Ghost().MaxWidth((std::max)(0.0, Composer().ActualWidth() - edge.Left - at.X - edge.Right));
        Controls::Canvas::SetLeft(Ghost(), edge.Left + at.X);
        Controls::Canvas::SetTop(Ghost(), edge.Top + at.Y);
        Ghost().Visibility(Visibility::Visible);
    }

    bool ChatPanel::RecallPast(int by)
    {
        if (ReadOnly()) return false;
        std::wstring now(Composer().Text());
        bool recalling = m_recall > 0 && now == m_recalled;
        if (!recalling)
        {
            // In words of several lines the keys are the box's own.
            if (by > 0 || now.find(L'\r') != std::wstring::npos || static_cast<size_t>(Composer().SelectionStart()) != now.size()) return false;
            m_prefix = now;
            m_recall = 0;
        }
        auto count = static_cast<int>(m_past.size());
        // Only those that begin with what was written, as F8 does at the prompt.
        for (int back = m_recall - by; back > 0 && back <= count; back -= by)
        {
            auto const& each = m_past[static_cast<size_t>(count - back)];
            if (each == m_prefix || _wcsnicmp(each.c_str(), m_prefix.c_str(), m_prefix.size()) != 0) continue;
            m_recall = back;
            m_put = each;
            Put(each, each.size());
            m_recalled = std::wstring(Composer().Text());
            return true;
        }
        if (by < 0) return recalling || !m_prefix.empty();
        // Past the newest: what was written before.
        m_recall = 0;
        m_put = m_prefix;
        Put(m_prefix, m_prefix.size());
        return true;
    }

    bool ChatPanel::ShellKey(VirtualKey key, bool shift, bool control)
    {
        if (GetKeyState(VK_MENU) < 0) return false;
        // Ctrl+C with nothing marked stops what runs, as in the terminal.
        if (control && !shift && key == VirtualKey::C && !Composer().SelectionLength() && m_shellTells && !m_shellWaits && KeysToShell)
        {
            KeysToShell(L"\x03");
            return true;
        }
        if (!m_shellWaits) return false;
        if (control && !shift && key == VirtualKey::L && KeysToShell)
        {
            KeysToShell(L"\x0c");
            return true;
        }
        if (Suggest().IsOpen()) return false;
        if ((key == VirtualKey::Up || key == VirtualKey::Down) && !shift && !control) return RecallPast(key == VirtualKey::Up ? -1 : 1);
        if ((key == VirtualKey::Right || (key == VirtualKey::End && !control)) && !shift && !m_ghost.empty())
        {
            auto written = std::wstring(Composer().Text()).size();
            auto text = m_ghost;
            // With Ctrl only its next word.
            if (control)
            {
                auto word = text.find_first_not_of(L' ', written);
                auto end = word == std::wstring::npos ? word : text.find(L' ', word);
                if (end != std::wstring::npos) text.resize(end);
            }
            Put(text, text.size());
            return true;
        }
        if (key == VirtualKey::Tab && !shift && !control && HasText() && Complete)
        {
            m_asked = std::wstring(Composer().Text());
            m_askToken = std::to_wstring(++m_asks);
            auto text = m_asked;
            std::replace(text.begin(), text.end(), L'\r', L'\n');
            auto caret = Composer().SelectionStart();
            if (text.front() == L'!')
            {
                text.erase(0, 1);
                caret = (std::max)(0, caret - 1);
            }
            Complete(text, caret, m_askToken);
            return true;
        }
        return false;
    }

    void ChatPanel::Completed(Value const& answer)
    {
        // Written on meanwhile, it is for other words.
        if (TextOf(answer, L"token") != m_askToken || std::wstring(Composer().Text()) != m_asked) return;
        auto all = answer.Find(L"all");
        if (!all || all->Items().empty()) return;
        std::vector<Offered> rows;
        std::vector<std::wstring> suggested;
        for (auto const& each : all->Items())
        {
            auto text = TextOf(each, L"text"), name = TextOf(each, L"name");
            if (text.empty()) continue;
            auto about = FirstLine(TextOf(each, L"about"));
            rows.push_back({ name.empty() ? text : name, about == name ? std::wstring() : about, GlyphOf(TextOf(each, L"kind")) });
            suggested.push_back(text);
        }
        if (rows.empty()) return;
        HideSuggestions();
        m_completing = true;
        m_completeFrom = NumberIn(answer, L"from") + (m_asked.front() == L'!' ? 1 : 0);
        m_completeLength = NumberIn(answer, L"length");
        if (suggested.size() == 1)
        {
            m_suggested = std::move(suggested);
            return ChooseSuggestion(0);
        }
        OpenSuggestions(rows, std::move(suggested), Strings::Get(L"SuggestCompletions"), 280);
    }

    void ChatPanel::ProbeKey(std::wstring const& name)
    {
        auto key = name == L"tab" ? VirtualKey::Tab : name == L"up" ? VirtualKey::Up : name == L"down" ? VirtualKey::Down : name == L"right" ? VirtualKey::Right : name == L"clear" ? VirtualKey::L : VirtualKey::Enter;
        if (ShellKey(key, false, name == L"clear")) return;
        if ((key == VirtualKey::Up || key == VirtualKey::Down) && Recall(key == VirtualKey::Up ? -1 : 1)) return;
        if (Suggest().IsOpen()) return key == VirtualKey::Down || key == VirtualKey::Up ? MoveSuggestion(key == VirtualKey::Up ? -1 : 1) : ChooseSuggestion(SuggestList().SelectedIndex());
        if (key == VirtualKey::Enter) Submit();
    }

    void ChatPanel::TypeHere(std::wstring const& text)
    {
        FocusComposer();
        if (text.empty() || ReadOnly()) return;
        std::wstring now(Composer().Text());
        auto from = static_cast<size_t>(Composer().SelectionStart());
        now.replace(from, static_cast<size_t>(Composer().SelectionLength()), text);
        Put(now, from + text.size());
    }
}
