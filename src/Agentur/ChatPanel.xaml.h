#pragma once

#include <functional>
#include <map>
#include "ChatPanel.g.h"
#include "Agents/Agent.h"
#include "Chat/Item.h"
#include "Chat/Progress.h"
#include "Chat/Runs.h"
#include "Services.h"

namespace winrt::Agentur::implementation
{
    /// Draws one conversation. The items come from the host; Core's Describe
    /// words them, and the page (Chat\chat.js) shows what it says.
    struct ChatPanel : ChatPanelT<ChatPanel>
    {
        ChatPanel() = default;
        void InitializeComponent();

        void Use(::Agentur::Services* services);
        /// Its page, for which a browser starts. Use does it, but for the
        /// quick window's: that one may be made long before it is shown.
        void Start();
        /// It is taken out of the window.
        void Leave();
        /// Asked to begin in a folder: the one given, or when it is empty,
        /// one that the user is to choose.
        std::function<void(std::wstring)> BeginIn;
        /// The user would not choose one after all.
        void NoFolder() { m_sendWhenBegun = false; }
        std::wstring const& Id() const { return m_id; }
        /// The conversation with this id, from now on; empty for one that has
        /// no folder yet.
        /// at: a place in it that a search gave.
        void Show(std::wstring const& id, std::wstring const& at = {}, bool focus = true);
        /// Its own title, or that it is new.
        std::wstring Title() const;
        void FocusComposer();
        /// Without a heading and in a narrower column, for when the left side
        /// is collapsed.
        void SetCalm(bool calm);
        /// Which one it is among those in the window: several have headings,
        /// and the active one's is stronger. left, top: another is there.
        void SetPlace(bool several, bool pinned, bool active, bool left, bool top);
        std::function<void()> Close;
        /// What has changed is to be shown, or not any more.
        std::function<void()> Changes;
        /// The tokens of this conversation are wanted.
        std::function<void()> Tokens;
        /// A project's limits are to be changed.
        std::function<void(long long)> Limits;
        /// To where agents are installed and signed in to.
        std::function<void()> SetUp;
        /// The user is to show where an agent's program is.
        std::function<void(std::wstring const& agent)> FindProgram;
        /// Keys pressed in the page that are the window's.
        std::function<void(std::wstring const&)> Key;
        /// Its conversation is to be reached from the phone, or not any more.
        std::function<void(bool on)> Reach;
        /// Esc, when it is not to stop the agent.
        std::function<void()> Escape;
        /// The message box became taller or lower.
        std::function<void()> Grew;
        /// It is the quick window's.
        bool Quick{ false };
        /// It is under this terminal, on its page, with the conversation that
        /// belongs to it: no greeting, and its message box at the bottom.
        std::wstring Terminal;
        /// On the board the terminal itself is in the panel too, above the box:
        /// the page that draws it.
        void HoldShell(Microsoft::UI::Xaml::UIElement const& page);
        /// The terminal's name may be another.
        void ShowTitle() { TitleText().Text(Title()); }
        /// Under a terminal: whether what is written is for its shell; the
        /// rest is for the agent. ToShell runs it, KeysToShell only types.
        std::function<bool(std::wstring const&)> ForShell;
        std::function<void(std::wstring const&)> ToShell, KeysToShell;
        /// Tab: what the shell would make of this text with the caret there;
        /// answered with Completed, which has the token.
        std::function<void(std::wstring const& text, int caret, std::wstring const& token)> Complete;
        /// tells: its shell says where commands begin and end, so the box
        /// stands for its prompt while it waits; folder: where it is.
        void SetShell(bool tells, bool waits, std::wstring const& folder);
        /// The shell's history, oldest first.
        void SetHistory(std::vector<std::wstring> history);
        /// It is under another terminal now.
        void ForgetPast() { m_said.clear(); m_talk = false; SetHistory({}); }
        void Completed(::Agentur::Core::Json::Value const& answer);
        /// What was typed in the terminal while its prompt is here.
        void TypeHere(std::wstring const& text);
        /// The focus is in the box, and nothing is written in it.
        bool IdleHere() { return Composer().FocusState() != Microsoft::UI::Xaml::FocusState::Unfocused && Composer().Text().empty(); }
        double BoxHeight() { return Box().ActualHeight() + (Waits().Visibility() == Microsoft::UI::Xaml::Visibility::Visible ? Waits().ActualHeight() + 8 : 0) +
                                             (Problem().IsOpen() ? Problem().ActualHeight() + 16 : 0); }
        /// Under a terminal its conversation is folded away, and what the agent
        /// does is seen in the terminal, until the user opens it or the agent
        /// asks something (DESIGN.md, "AI under the terminal").
        bool Folded() const { return !Terminal.empty() && !m_talk && m_state != L"waiting"; }
        void OnTalk(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        /// Nothing has been said in it yet.
        bool Empty() const;
        void KeepDraft();
        /// What was written in the other window meanwhile.
        void TakeDraft();
        /// It waits out of sight, where nothing new comes to it: what it shows next is asked for anew.
        void Rest();
        /// All of it anew: it was not on show.
        void ShowAgain();
        /// The text size from Settings, in the page and the message box.
        void ShowSize();
        /// Pictures and files to go with the next message.
        fire_and_forget AttachAsync(std::vector<std::wstring> paths);

        void OnClose(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { if (Close) Close(); }
        void OnChanges(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { if (Changes) Changes(); }
        void OnAttach(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnDictate(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnDraggedOver(IInspectable const&, Microsoft::UI::Xaml::DragEventArgs const&);
        fire_and_forget OnDropped(IInspectable const&, Microsoft::UI::Xaml::DragEventArgs const&);
        void OnCaretMoved(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { ShowSuggestions(); }
        void OnComposerLeft(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSuggestionClicked(IInspectable const&, Microsoft::UI::Xaml::Controls::ItemClickEventArgs const&);

        void OnSend(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnTextChanged(IInspectable const&, Microsoft::UI::Xaml::Controls::TextChangedEventArgs const&);
        void OnComposerKey(IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);

        /// For the probe (ChatProbe).
        Microsoft::UI::Xaml::Controls::WebView2 View() { return Page(); }
        void Write(std::wstring const& text) { Composer().Text(text); Submit(); }
        void WriteDraft(std::wstring const& text) { Composer().Text(text); Composer().SelectionStart(static_cast<int>(text.size())); ShowSuggestions(); }
        /// "tab", "up", "down", "right", "clear" or "enter" in the box under a terminal.
        void ProbeKey(std::wstring const& name);
        std::wstring ProbeShell() { return L"[" + std::wstring(Composer().Text()) + L"] ghost [" + m_ghost + L"] goes [" + std::wstring(ShellGoes().Text()) + L"] folder [" + std::wstring(ShellFolder().Text()) + L"] list " + (Suggest().IsOpen() ? std::to_wstring(m_suggested.size()) : L"closed") + L", history " + std::to_wstring(m_history.size()); }
        /// "Install" at this agent.
        void Install(std::wstring const& agent);
        void Pick() { ChooseSuggestion(SuggestList().SelectedIndex()); }
        /// "Send now" on the first message that waits; false when it has none.
        bool PressSendNow();
        void OpenModels() { ModelMenu().ShowAt(ModelButton()); }
        void OpenModes() { ModeMenu().ShowAt(ModeButton()); }
        void OpenPace() { PaceFlyout().ShowAt(TokensButton()); }
        Microsoft::UI::Xaml::UIElement PaceView() { return PaceFlyout().Content(); }
        /// The list of sub-agents, when their tag is there.
        void OpenSubAgents() { if (AgentsTag().Visibility() == Microsoft::UI::Xaml::Visibility::Visible) AgentsFlyout().ShowAt(AgentsTag()); }
        Microsoft::UI::Xaml::UIElement SubAgentsView() { return AgentsFlyout().Content(); }
        Microsoft::UI::Xaml::UIElement BoxView() { return Box(); }
        /// Shift+Tab: all but the one that asks about nothing.
        void NextMode();
        void OnTokens(IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&) { PaceFlyout().Hide(); if (Tokens) Tokens(); }
        void OnModeClicked(IInspectable const&, Microsoft::UI::Xaml::Controls::ItemClickEventArgs const&);
        void OnSubAgentClicked(IInspectable const&, Microsoft::UI::Xaml::Controls::ItemClickEventArgs const&);
        void Submit();
        bool PageReady() const { return m_pageReady; }
        std::map<std::wstring, ::Agentur::Core::Chat::Item> const& Items() const { return m_items; }

    private:
        fire_and_forget StartPage();
        bool m_started{ false };
        void PaintPage();
        void Report();
        /// Says so when the agent is not on this PC. told: the host has.
        bool ShowMissing(bool told);
        /// No agent is on this PC, as far as it has been looked for.
        bool NoneThere() const;
        /// The page to choose one is on show in place of the message box.
        bool Choosing() const { return NoneThere() && Empty() && Terminal.empty() && !Quick; }
        void ShowStart();
        Microsoft::UI::Xaml::Controls::Button m_firstInstall{ nullptr };
        void OnPageMessage(std::wstring const& json);
        void OnItems(::Agentur::Core::Json::Value const& message);
        void Post(::Agentur::Core::Json::Value const& message);
        void SendAll();
        void Tell(wchar_t const* type, std::initializer_list<std::pair<wchar_t const*, ::Agentur::Core::Json::Value>> more = {});
        void Refresh();
        void FillModels(::Agentur::Core::Json::Value const& status);
        void FillModes(::Agentur::Core::Json::Value const& status);
        void ChooseMode(std::wstring const& mode);
        void ShowMode();
        /// The agent of the conversation, or the one that a new one gets.
        ::Agentur::Core::Agents::Agent const& Who() const;
        void FillAgents(std::wstring const& folder);
        ::Agentur::Core::Chat::Setting Words() const;
        void UpdateButton();
        void Arrange();
        /// What the page's end says while the agent works.
        void TellProgress();
        /// What each command that runs now takes of the PC, by its item, for
        /// the rings at the end of the chat and on background tasks' cards.
        std::map<std::wstring, ::Agentur::Core::Json::Value> Uses() const;
        void TellTurns(bool working);
        /// The error at the end that the user can have tried again, or empty.
        std::wstring Retry();
        /// Which of the names in the page are files.
        fire_and_forget FindNamesAsync(std::vector<std::wstring> names);
        /// Over the chat, as the Git view opens one; in the editor when it
        /// cannot be shown there.
        void OpenFile(std::wstring const& place);
        void ShowContext();
        /// The Remote Control tag after the model in the bar under the message box.
        void ShowRemote(::Agentur::Core::Json::Value const* status);
        /// The tag after the model that counts the sub-agents at work, and
        /// the list that a click on it opens.
        void ShowSubAgents();
        void FillSubAgents();
        std::vector<::Agentur::Core::Chat::SubAgent> m_subAgents;
        bool m_subAgentsOpen{ false };
        /// The tokens at the top: those written in all, and how fast now.
        void ShowTokens(::Agentur::Core::Json::Value const* status);
        /// "" while nothing has been said in it: an empty chat's draft is the
        /// same wherever it is.
        std::wstring DraftKey() const { return !Terminal.empty() && m_id.empty() ? L"under " + Terminal : Empty() && Terminal.empty() ? std::wstring() : m_id; }
        ::Agentur::Core::Agents::Message Written();
        void SetWritten(::Agentur::Core::Agents::Message const& draft);
        bool HasText();
        /// At work, or about to be: a message has to wait.
        bool Running() const { return m_state == L"working" || m_state == L"waiting" || m_state == L"queued"; }
        void ShowAttached();
        void ShowWaits(::Agentur::Core::Json::Value const* status);
        fire_and_forget PasteAsync();
        static bool HoldsFiles();

        void ShowSuggestions();
        void HideSuggestions();
        struct Offered { std::wstring Name, About; wchar_t const* Glyph; };
        void OpenSuggestions(std::vector<Offered> const& rows, std::vector<std::wstring> suggested, std::wstring const& name, double wide);

        /// The box's part of a shell (ChatPanel.Shell.cpp).
        bool IsForShell(std::wstring const& text) const;
        /// A key that a prompt has an answer to; true when it was one.
        bool ShellKey(Windows::System::VirtualKey key, bool shift, bool control);
        bool RecallPast(int by);
        void ShowShell();
        void ShowGhost();
        void ShowTalk();
        /// The conversation is open.
        bool m_talk{ false };
        int m_folded{ -1 };
        void Remember(std::wstring const& text);
        void Put(std::wstring const& text, size_t caret);
        bool m_shellTells{ false }, m_shellWaits{ false };
        std::wstring m_shellFolder;
        /// Its history, and what was said here since, to it or to the agent.
        std::vector<std::wstring> m_history, m_said, m_past;
        /// What was written when Up began to look, and what the history adds to it.
        std::wstring m_prefix, m_ghost;
        /// What Tab asked: the text then, and where in it the answer goes.
        std::wstring m_asked, m_askToken;
        int m_asks{ 0 };
        bool m_completing{ false };
        size_t m_completeFrom{ 0 }, m_completeLength{ 0 };
        void MoveSuggestion(int by);
        void ChooseSuggestion(int index);
        fire_and_forget FindFilesAsync(std::wstring folder);
        bool ReadOnly() const;
        ::Agentur::Core::Json::Value const* Status() const;
        /// The open card that words written in the box answer, or none.
        ::Agentur::Core::Chat::Item const* Asking() const;
        /// The field of a form that they answer, or empty.
        static std::wstring AskedField(::Agentur::Core::Chat::Item const& item);

        ::Agentur::Services* m_services{};
        std::wstring m_id;
        std::wstring m_state;
        std::wstring m_menuItem;
        /// What the pickers were last filled with.
        std::string m_filled;
        /// What the agent offers, with its own name for one Agentur does not know.
        std::vector<std::pair<std::wstring, std::wstring>> m_modes;
        std::wstring m_mode;
        /// The focus is in the message box, or on one of its buttons.
        bool m_focused{ false };
        void ShowEdge();
        /// The page shows the agent's task list above the box; and whether it
        /// stands on it, with nothing between them, as the page was told.
        bool m_todo{ false }, m_joined{ false };
        void ShowJoin();
        /// In the order they came, by id.
        std::map<std::wstring, ::Agentur::Core::Chat::Item> m_items;
        std::vector<std::wstring> m_order;
        std::vector<::Agentur::Core::Agents::Attached> m_attached;
        /// Pictures being made ready.
        int m_preparing{ 0 };
        bool m_sendWhenReady{ false };
        /// The draft as it was put in the box, which is not the user typing.
        std::wstring m_put;
        /// What the agent suggests to say, shown in the empty box; Tab takes it.
        std::wstring m_offer;
        void ShowOffer();
        /// The conversation the host has been told that they write in.
        std::wstring m_typedIn;
        std::string m_waitsShown;
        /// The waiting messages opened by a click, whole and on several lines.
        std::set<std::wstring> m_waitsOpen;
        std::vector<int> m_heard;
        /// What the bar at the top says of the agent, and of which.
        std::wstring m_lacks;
        bool m_begun{ false };
        bool m_several{ false }, m_pinned{ false }, m_active{ true };

        /// Up and Down in the box: what was sent in it before, oldest first,
        /// once each in a row.
        std::vector<std::wstring> Sent() const;
        /// by: -1 an older one, 1 a newer one. False when the keys are the
        /// box's own: it has words that were not brought back this way.
        bool Recall(int by);
        /// How far back the box is, 1 for the last sent, and what it was given
        /// then, as the box has it.
        int m_recall{ 0 };
        std::wstring m_recalled;

        ::Agentur::Core::Chat::Writing m_writing;
        std::vector<std::wstring> m_suggested;
        /// Closed with Esc: not again for the same word.
        size_t m_dismissed{ SIZE_MAX };
        /// The project's files, for "@".
        std::wstring m_filesOf;
        std::vector<std::wstring> m_files;
        ULONGLONG m_filesAt{ 0 };
        bool m_finding{ false };
        /// Commands and reads in a row, as the page last got them.
        std::vector<::Agentur::Core::Chat::Run> m_runs;
        std::string m_progress, m_uses;
        /// What the turns changed: as the page last got it, whether it may be
        /// another now, and whether the agent worked then.
        std::string m_turns;
        bool m_turnsDue{ false }, m_turnsWorking{ false };
        /// There are older and newer items than those here.
        bool m_older{ false }, m_newer{ false };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_written{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_minute{ nullptr };
        /// While the agent works: the speed falls when nothing comes.
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_second{ nullptr };
        ::Agentur::Core::Chat::Speed m_speed;
        /// The conversation m_speed is of.
        std::wstring m_speedOf;
        /// The last minute of m_speed, for the graph; and the conversation it
        /// is of. While the graph is open, it goes on also when nothing comes.
        ::Agentur::Core::Chat::Pace m_pace;
        std::wstring m_paceOf;
        bool m_paceOpen{ false };
        void ShowPace();
        bool m_warm{ false };
        std::wstring m_sendIcon;
        std::wstring m_remote;
        bool m_pageReady{ false };
        /// Of Look, that the page has.
        int m_look{ 0 };
        bool m_calm{ false };
        /// Send was pressed before there was a folder.
        bool m_sendWhenBegun{ false };
        bool m_filling{ false };
    };
}

namespace winrt::Agentur::factory_implementation
{
    struct ChatPanel : ChatPanelT<ChatPanel, implementation::ChatPanel>
    {
    };
}
