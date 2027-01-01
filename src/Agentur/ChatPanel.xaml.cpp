#include "pch.h"
#include "ChatPanel.xaml.h"
#include "Git/View.h"
#include "Rings.h"
#if __has_include("ChatPanel.g.cpp")
#include "ChatPanel.g.cpp"
#endif
#include <fstream>
#include <winrt/Microsoft.Web.WebView2.Core.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Provider.h>
#include <shobjidl.h>
#include "Chat/Describe.h"
#include "Chat/Context.h"
#include "Chat/Form.h"
#include "Chat/Progress.h"
#include "Icons.h"
#include "Link.h"
#include "Phone.h"
#include "Lines.h"
#include "Strings.h"
#include "Native/Gauge.h"
#include "Native/TextScale.h"
#include "Times.h"
#include "Trace.h"
#include "WebPage.h"
#include "Native/Editor.h"
#include "FileView.h"
#include "Native/Files.h"
#include "Native/Pictures.h"
#include "Native/Shell.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Core = ::Agentur::Core;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
using Core::Json::TextOf;
using Core::Json::Value;

namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr wchar_t const* PageTexts[]{
            L"PageAllow", L"PageDeny", L"PageDenyWhy", L"PageSend", L"PageBack", L"PageNext", L"PageOther", L"PageApprove",
            L"PageApproveEdits", L"PageKeep", L"PageKeepWhat", L"PageDecline", L"PageStop", L"PageShowAll", L"Close", L"PageNewest", L"PageLatest", L"PageIn", L"PageOut",
            L"PageStep", L"PageConversation", L"PageOpenLink", L"PageDone", L"PageRequired", L"PageChoose", L"PageRange", L"PageLeast", L"PageMost", L"PageCopy", L"PageRetry", L"PageFromOther", L"PageNoteAgentur" };

    }

    void ChatPanel::InitializeComponent()
    {
        ChatPanelT::InitializeComponent();
        ::Agentur::Rings::Heed(ContextRing());
        ActualThemeChanged([this](auto&&, auto&&) { PaintPage(); });
        // Esc stops the agent wherever the focus is in the chat.
        KeyDown([this](auto&&, Input::KeyRoutedEventArgs const& e)
        {
            if (e.Key() != Windows::System::VirtualKey::Escape) return;
            if (Escape) Escape();
            else if (Running()) Tell(Link::Type::Stop);
            e.Handled(true);
        });
        auto queue = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        m_written = queue.CreateTimer();
        m_written.Interval(std::chrono::seconds(1));
        m_written.IsRepeating(false);
        m_written.Tick([this](auto&&, auto&&) { KeepDraft(); });
        m_minute = queue.CreateTimer();
        m_minute.Interval(std::chrono::seconds(20));
        m_minute.Tick([this](auto&&, auto&&) { ShowContext(); });
        m_minute.Start();
        m_second = queue.CreateTimer();
        m_second.Interval(std::chrono::seconds(1));
        m_second.Tick([this](auto&&, auto&&)
        {
            ShowTokens(Status());
            // Their clocks go on.
            if (m_subAgentsOpen) FillSubAgents();
        });
        AgentsFlyout().Opened([this](auto&&, auto&&) { m_subAgentsOpen = true; FillSubAgents(); ShowTokens(Status()); });
        AgentsFlyout().Closed([this](auto&&, auto&&) { m_subAgentsOpen = false; ShowTokens(Status()); });
        PaceHeading().Text(Strings::Get(L"TokensGraph"));
        PaceSpan().Text(Strings::Format(L"TokensSeconds", { std::to_wstring(Core::Chat::Pace::Length - 1) }));
        PaceNowText().Text(Strings::Get(L"TokensCurrent"));
        PaceHighestText().Text(Strings::Get(L"TokensHighest"));
        PaceAverageText().Text(Strings::Get(L"TokensAverage"));
        PaceAll().Content(box_value(Strings::Get(L"TokenUse")));
        PaceFlyout().Opened([this](auto&&, auto&&) { m_paceOpen = true; ShowTokens(Status()); });
        PaceFlyout().Closed([this](auto&&, auto&&) { m_paceOpen = false; ShowTokens(Status()); });
        auto name = [](FrameworkElement const& element, wchar_t const* key)
        {
            ToolTipService::SetToolTip(element, box_value(Strings::Get(key)));
            Automation::AutomationProperties::SetName(element, Strings::Get(key));
        };
        name(CloseButton(), L"BoardOff");
        name(AttachButton(), L"AttachTip");
        name(DictateButton(), L"DictateTip");
        Box().GotFocus([this](auto&&, auto&&) { m_focused = true; ShowEdge(); });
        Box().LostFocus([this](auto&&, auto&&) { m_focused = false; ShowEdge(); });
        Box().SizeChanged([this](auto&&, SizeChangedEventArgs const& e)
        {
            // The mode has only its icon when there is little room.
            bool wide = e.NewSize().Width >= 600;
            ModeText().Visibility(wide ? Visibility::Visible : Visibility::Collapsed);
            ModelText().MaxWidth(std::clamp(e.NewSize().Width - (wide ? 380.0 : 230.0), 80.0, 240.0));
            SuggestList().Width((std::min)(e.NewSize().Width - 2.0, 560.0));
            if (Grew) Grew();
        });
    }

    void ChatPanel::Start()
    {
        if (!std::exchange(m_started, true)) StartPage();
    }

    ::Agentur::Core::Agents::Message ChatPanel::Written()
    {
        ::Agentur::Core::Agents::Message written(std::wstring(Composer().Text()));
        written.Files = m_attached;
        return written;
    }

    void ChatPanel::SetWritten(::Agentur::Core::Agents::Message const& draft)
    {
        m_put = draft.Text;
        if (draft.Text != Composer().Text())
        {
            Put(draft.Text, draft.Text.size());
        }
        m_attached = draft.Files;
        ShowAttached();
    }

    bool ChatPanel::HasText() { return std::wstring_view(Composer().Text()).find_first_not_of(L" \t\r\n") != std::wstring_view::npos; }

    void ChatPanel::ShowOffer()
    {
        auto words = !m_offer.empty() ? m_offer : Strings::Get(Terminal.empty() ? L"ComposerBox/PlaceholderText" : m_shellTells && !m_shellWaits ? L"TerminalBoxRuns" : L"TerminalBox");
        if (Composer().PlaceholderText() != words)
        {
            Composer().PlaceholderText(words);
            Automation::AutomationProperties::SetHelpText(Composer(), m_offer.empty() ? L"" : Strings::Format(L"SuggestedTip", { m_offer }));
        }
        // Only the suggestion, not what is written.
        auto style = !m_offer.empty() && Composer().Text().empty() ? Windows::UI::Text::FontStyle::Italic : Windows::UI::Text::FontStyle::Normal;
        if (Composer().FontStyle() != style) Composer().FontStyle(style);
    }

    void ChatPanel::KeepDraft()
    {
        if (!m_services || !m_begun) return;
        auto key = DraftKey();
        auto written = Written();
        if (m_services->Drafts[key] == written) return;
        m_services->Drafts[key] = written;
        auto message = Link::Make(Link::Type::Draft);
        // Only the user's own words are for the next time the window opens.
        message.Set(L"text", key.empty() ? Core::Chat::OwnWords(written.Text, m_services->Put) : written.Text);
        message.Set(L"files", ::Agentur::Core::Agents::Message::ToJson(written.Files));
        message.Set(L"id", key);
        m_services->Send(message);
    }

    void ChatPanel::TakeDraft()
    {
        if (!m_services || !m_begun) return;
        if (auto draft = m_services->Drafts[DraftKey()]; !(draft == Written())) SetWritten(draft);
    }

    void ChatPanel::Rest()
    {
        KeepDraft();
        m_begun = false;
    }

    void ChatPanel::ShowAgain() { if (m_pageReady) SendAll(); }

    void ChatPanel::ShowSize()
    {
        double size = 14 * ::Agentur::Native::TextScale::Chosen;
        bool colours = std::exchange(m_look, ::Agentur::Look::Version()) != ::Agentur::Look::Version();
        if (Composer().FontSize() == size && !colours) return;
        Composer().FontSize(size);
        FontSize(size);
        Arrange();
        if (m_pageReady) Post(::Agentur::Native::TextScale::Message(XamlRoot()));
    }

    void ChatPanel::Use(::Agentur::Services* services)
    {
        m_services = services;
        m_heard = { m_services->ItemsArrived.Add([this](Value const& message) { OnItems(message); }),
                    m_services->ConversationChanged.Add([this](std::wstring const& id, bool) { if (id == m_id) Refresh(); }),
                    m_services->SettingsChanged.Add([this] { ShowSize(); Refresh(); }),
                    m_services->AgentsChanged.Add([this] { Refresh(); }),
                    // For the rings of the command that runs.
                    m_services->UsageChanged.Add([this] { if (m_pageReady) TellProgress(); }) };
        ShowSize();
        Refresh();
        // Last: until it hears of something, it counts as closed.
        if (!Quick) Start();
    }

    void ChatPanel::Leave()
    {
        KeepDraft();
        m_written.Stop();
        m_minute.Stop();
        m_second.Stop();
        HideSuggestions();
        // As many, and in the order, as Use added them: one left behind is
        // called on a panel that is gone.
        if (m_heard.size() == 5)
        {
            m_services->ItemsArrived.Remove(m_heard[0]);
            m_services->ConversationChanged.Remove(m_heard[1]);
            m_services->SettingsChanged.Remove(m_heard[2]);
            m_services->AgentsChanged.Remove(m_heard[3]);
            m_services->UsageChanged.Remove(m_heard[4]);
        }
        m_heard.clear();
        m_pageReady = false;
        Page().Close();
        BeginIn = nullptr;
        Close = Escape = Grew = Changes = nullptr;
        Key = nullptr;
        Reach = nullptr;
    }

    // ------------------------------------------------------------- the page

    fire_and_forget ChatPanel::StartPage()
    {
        auto strong = get_strong();
        using namespace Microsoft::Web::WebView2::Core;
        if (!co_await ::Agentur::WebPage::StartAsync(Page(), [this] { return m_services && m_heard.empty(); }))
        {
            if (m_services && m_heard.empty()) co_return;
            Problem().Message(Strings::Get(L"NoWebView"));
            Problem().Severity(InfoBarSeverity::Error);
            Problem().IsOpen(true);
            co_return;
        }
        auto core = Page().CoreWebView2();
        core.WebMessageReceived([weak = get_weak()](CoreWebView2 const&, CoreWebView2WebMessageReceivedEventArgs const& args)
        {
            auto self = weak.get();
            if (!self || !std::wstring_view(args.Source()).starts_with(::Agentur::WebPage::Origin)) return;
            // Files dropped on the page.
            std::vector<std::wstring> files;
            if (auto objects = args.AdditionalObjects())
                for (auto const& each : objects)
                    if (auto file = each.try_as<CoreWebView2File>()) files.emplace_back(file.Path());
            if (!files.empty()) self->AttachAsync(std::move(files));
            else self->OnPageMessage(std::wstring(args.WebMessageAsJson()));
        });
        core.ContextMenuRequested([weak = get_weak()](CoreWebView2 const& sender, CoreWebView2ContextMenuRequestedEventArgs const& args)
        {
            auto items = args.MenuItems();
            for (uint32_t i = items.Size(); i-- > 0;)
            {
                auto name = items.GetAt(i).Name();
                if (name != L"copy" && name != L"selectAll" && name != L"copyLinkLocation" && name != L"cut" && name != L"paste") items.RemoveAt(i);
            }
            auto details = sender.Environment().CreateContextMenuItem(Strings::Get(L"PageCopyDetails"), nullptr, CoreWebView2ContextMenuItemKind::Command);
            details.CustomItemSelected([weak](auto&&, auto&&)
            {
                auto self = weak.get();
                if (!self) return;
                auto item = self->m_items.find(self->m_menuItem);
                if (item == self->m_items.end()) return;
                Windows::ApplicationModel::DataTransfer::DataPackage package;
                package.SetText(Core::Json::Write(item->second.ToJson()));
                Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(package);
            });
            items.Append(details);
            // An answer can be reported; the user reads and sends it.
            auto self = weak.get();
            if (!self) return;
            auto item = self->m_items.find(self->m_menuItem);
            if (item == self->m_items.end() || item->second.Kind != Core::Chat::Kind::Answer) return;
            auto report = sender.Environment().CreateContextMenuItem(Strings::Get(L"Report"), nullptr, CoreWebView2ContextMenuItemKind::Command);
            report.CustomItemSelected([weak](auto&&, auto&&) { if (auto self = weak.get()) self->Report(); });
            items.Append(report);
        });
        core.ProcessFailed([weak = get_weak()](CoreWebView2 const& sender, CoreWebView2ProcessFailedEventArgs const& args)
        {
            ::Agentur::Trace::Log(L"chat: the page failed (" + std::to_wstring(static_cast<int>(args.ProcessFailedKind())) + L")");
            if (args.ProcessFailedKind() != CoreWebView2ProcessFailedKind::RenderProcessExited) return;
            if (auto self = weak.get()) self->m_pageReady = false;
            sender.Reload();
        });
        PaintPage();
        core.Navigate(std::wstring(::Agentur::WebPage::Origin) + L"chat.html");
    }

    void ChatPanel::Report()
    {
        auto item = m_items.find(m_menuItem);
        if (item == m_items.end()) return;
        // A mail address longer than this is not opened by every program.
        constexpr size_t Most = 1800;
        auto escaped = [](std::wstring const& text) { return std::wstring(Windows::Foundation::Uri::EscapeComponent(text)); };
        auto address = L"mailto:agentur@nagel.se?subject=" + escaped(Strings::Get(L"ReportSubject")) + L"&body=" +
            escaped(Strings::Format(L"ReportText", { Who().Names.Agent, ::Agentur::Native::Shell::Version(), L"\r\n" }) + L"\r\n\r\n");
        auto text = Core::Chat::Visible(item->second.Text);
        auto fits = [&](size_t length) { return address.size() + escaped(text.substr(0, length)).size() <= Most; };
        size_t from = 0, to = text.size();
        while (from < to)
        {
            auto half = (from + to + 1) / 2;
            fits(half) ? from = half : to = half - 1;
        }
        // Not between the two halves of a sign.
        if (from && from < text.size() && IS_HIGH_SURROGATE(text[from - 1])) --from;
        ::Agentur::Native::Editor::OpenLink(address + escaped(text.substr(0, from)));
    }

    void ChatPanel::PaintPage() { ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark); }

    void ChatPanel::Post(Value const& message)
    {
        if (m_pageReady) Page().CoreWebView2().PostWebMessageAsJson(Core::Json::WriteCompact(message));
    }

    void ChatPanel::OnPageMessage(std::wstring const& json)
    {
        auto message = Core::Json::Parse(json);
        if (!message) return;
        auto type = TextOf(*message, L"type");
        if (type == L"ready")
        {
            m_pageReady = true;
            m_todo = m_joined = false;
            ShowJoin();
            m_progress.clear();
            m_uses.clear();
            m_turns.clear();
            m_turnsDue = true;
            ::Agentur::Trace::Log(L"chat: page ready");
            auto texts = Value::MakeObject();
            for (auto key : PageTexts) texts.Set(key, Strings::Get(key));
            for (auto key : ::Agentur::FileView::Texts) texts.Set(key, Strings::Get(key));
            auto hello = Value::MakeObject();
            hello.Set(L"type", L"texts");
            hello.Set(L"texts", texts);
            hello.Set(L"lang", Strings::Language());
            ::Agentur::Native::TextScale::Tell(hello, XamlRoot());
            Post(hello);
            Arrange();
            SendAll();
        }
        else if (type == L"answer")
        {
            if (auto answer = message->Find(L"answer"))
                Tell(Link::Type::Answer, { { L"item", TextOf(*message, L"item") }, { L"answer", *answer } });
        }
        else if (type == L"stopTask") Tell(Link::Type::StopTask, { { L"item", TextOf(*message, L"item") } });
        else if (type == L"stop")
        {
            if (Escape) Escape();
            else if (Running()) Tell(Link::Type::Stop);
        }
        else if (type == L"key")
        {
            if (Key) Key(TextOf(*message, L"key"));
        }
        else if (type == L"older") Tell(Link::Type::Older, { { L"before", TextOf(*message, L"before") } });
        else if (type == L"newer") Tell(Link::Type::Newer, { { L"after", TextOf(*message, L"after") } });
        else if (type == L"steps") Tell(Link::Type::Steps, { { L"item", TextOf(*message, L"item") } });
        else if (type == L"latest") Tell(Link::Type::Show);
        else if (type == L"todo")
        {
            m_todo = Core::Json::IsSet(*message, L"shown");
            ShowJoin();
        }
        else if (type == L"menu") m_menuItem = TextOf(*message, L"item");
        else if (type == L"link") ::Agentur::Native::Editor::OpenLink(TextOf(*message, L"url"));
        else if (type == L"names")
        {
            std::vector<std::wstring> names;
            if (auto list = message->Find(L"names"))
                for (auto const& each : list->Items())
                    if (auto name = each.AsString(); name && names.size() < 1000) names.push_back(*name);
            FindNamesAsync(std::move(names));
        }
        else if (type == L"retry")
        {
            // It may have gone on since.
            if (auto item = Retry(); !item.empty() && item == TextOf(*message, L"item")) Tell(Link::Type::Say, { { L"text", Strings::Get(L"PageRetry") } });
        }
        else if (type == L"copy")
        {
            Windows::ApplicationModel::DataTransfer::DataPackage package;
            package.SetText(TextOf(*message, L"text"));
            Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(package);
        }
        else if (type == L"file") OpenFile(TextOf(*message, L"path"));
        else if (type == L"edit") ::Agentur::FileView::Edit(TextOf(*message, L"path"));
    }

    void ChatPanel::OnItems(Value const& message)
    {
        if (TextOf(message, L"id") != m_id) return;
        bool reset = Core::Json::IsSet(message, L"reset");
        if (reset)
        {
            m_items.clear();
            m_order.clear();
        }
        bool older = Core::Json::IsSet(message, L"older");
        // Steps of a sub-agent: they belong where its call is.
        auto under = TextOf(message, L"under");
        auto call = under.empty() ? m_items.end() : m_items.find(under);
        if (!under.empty() && call == m_items.end()) return;
        std::vector<std::wstring> before;
        bool runs = reset || older;
        auto setting = Words();
        auto views = Value::MakeArray();
        if (auto items = message.Find(L"items"))
            for (auto const& each : items->Items())
            {
                auto item = Core::Chat::Item::FromJson(each);
                // The task list as it is now: on the message box, and not in the conversation.
                if (item.Id == Core::Chat::TodoNow)
                {
                    views.Append(Core::Chat::Describe(item, setting));
                    continue;
                }
                // Its last words are the call's answer, which stands there.
                if (!under.empty() && &each == &items->Items().back() && Core::Chat::IsAnswerOf(call->second, item)) continue;
                views.Append(Core::Chat::Describe(item, setting));
                if (!m_items.contains(item.Id)) (older || !under.empty() ? before : m_order).push_back(item.Id);
                runs = runs || item.Kind != Core::Chat::Kind::Answer || !m_items.contains(item.Id);
                // Those of the turn that goes on are summed up when it is over.
                m_turnsDue = m_turnsDue || item.Kind == Core::Chat::Kind::User || (item.Kind == Core::Chat::Kind::Activity && !m_turnsWorking);
                m_items[item.Id] = std::move(item);
            }
        auto to = under.empty() ? m_order.begin() : std::find(m_order.begin(), m_order.end(), under);
        if (!under.empty() && to != m_order.end()) ++to;
        m_order.insert(to, before.begin(), before.end());
        auto out = Value::MakeObject();
        out.Set(L"type", L"items");
        out.Set(L"reset", reset);
        out.Set(L"items", views);
        for (auto name : { L"older", L"newer", L"before", L"after", L"at", L"under" })
            if (auto value = message.Find(name)) out.Set(name, *value);
        if (reset || message.Find(L"before")) m_older = !TextOf(message, L"before").empty();
        if (reset || message.Find(L"after")) m_newer = !TextOf(message, L"after").empty();
        if (reset) m_turns.clear();
        m_turnsDue = m_turnsDue || reset || older || message.Find(L"after");
        if (runs)
        {
            std::vector<Core::Chat::Item const*> all;
            for (auto const& id : m_order) all.push_back(&m_items[id]);
            if (auto now = Core::Chat::RunsIn(all, setting); reset || now != m_runs)
            {
                auto list = Value::MakeArray();
                for (auto const& run : now) list.Append(run.ToJson());
                out.Set(L"runs", list);
                m_runs = std::move(now);
            }
        }
        Post(out);
        TellProgress();
        ShowSubAgents();
        UpdateButton();
        ShowTalk();
    }

    void ChatPanel::SendAll()
    {
        if (!m_id.empty()) Tell(Link::Type::Show);
    }

    // ---------------------------------------------------- the conversation

    Value const* ChatPanel::Status() const
    {
        if (m_services)
            for (auto const& conversation : m_services->Conversations)
                if (TextOf(conversation, L"id") == m_id) return &conversation;
        return nullptr;
    }

    Core::Agents::Agent const& ChatPanel::Who() const
    {
        auto status = Status();
        if (status || !m_services) return Core::Agents::Of(status ? TextOf(*status, L"agent") : L"");
        // As the host will choose.
        return Core::Agents::Of(Core::Agents::Preferred(m_services->Settings.LastAgent, [this](std::wstring const& id) -> std::optional<bool>
        {
            for (auto const& each : m_services->Agents)
                if (TextOf(each, L"id") == id && TextOf(each, L"state") != L"looking") return TextOf(each, L"state") == L"there";
            return std::nullopt;
        }));
    }

    Core::Chat::Setting ChatPanel::Words() const
    {
        auto status = Status();
        return { [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); },
                 status ? TextOf(*status, L"folder") : L"", Who().Names, m_services && m_services->Settings.ShowCommands };
    }

    std::wstring ChatPanel::AskedField(Core::Chat::Item const& item)
    {
        auto form = Core::Chat::Form::Read(item.Input);
        if (form.Unknown || form.Fields.size() != 1) return {};
        auto const& field = form.Fields[0];
        return field.Is == Core::Chat::Form::Field::Kind::Text || field.Other ? field.Name : std::wstring();
    }

    Core::Chat::Item const* ChatPanel::Asking() const
    {
        for (auto const& [id, item] : m_items)
            if (item.Kind == Core::Chat::Kind::Request && item.State == Core::Chat::State::Open &&
                (item.Name == L"AskUserQuestion" || item.Name == L"ExitPlanMode" || (item.Name == L"elicitation" && !AskedField(item).empty())))
                return &item;
        return nullptr;
    }

    void ChatPanel::Tell(wchar_t const* type, std::initializer_list<std::pair<wchar_t const*, Value>> more)
    {
        auto message = Link::Make(type);
        message.Set(L"id", m_id);
        for (auto const& [name, value] : more) message.Set(name, value);
        m_services->Send(message);
    }

    std::wstring ChatPanel::Title() const
    {
        // On the board a terminal has the name it has on the left.
        if (!Terminal.empty() && m_services)
            for (auto const& each : m_services->Terminals)
                if (TextOf(each, L"id") == Terminal) return TextOf(each, L"title");
        auto status = Status();
        auto title = status ? TextOf(*status, L"title") : L"";
        return title.empty() ? Strings::Get(L"NewChat") : title;
    }

    void ChatPanel::Show(std::wstring const& id, std::wstring const& at, bool focus)
    {
        if (id != m_id || !m_begun)
        {
            KeepDraft();
            HideSuggestions();
            m_begun = true;
            m_id = id;
            m_typedIn.clear();
            m_items.clear();
            m_order.clear();
            // What was written before there was a folder is there still.
            SetWritten(m_services->Drafts[DraftKey()]);
            Refresh();
            if (id.empty())
            {
                // The page still has the one before.
                auto nothing = Value::MakeObject();
                nothing.Set(L"type", L"items");
                nothing.Set(L"reset", true);
                nothing.Set(L"items", Value::MakeArray());
                Post(nothing);
            }
            else if (m_pageReady) Tell(Link::Type::Show, { { L"at", at } });
        }
        else if (!at.empty()) Tell(Link::Type::Show, { { L"at", at } });
        if (focus) FocusComposer();
        if (!id.empty() && std::exchange(m_sendWhenBegun, false) && Empty()) Submit();
    }

    void ChatPanel::FocusComposer()
    {
        if (StartPlace().Visibility() == Visibility::Visible && m_firstInstall) m_firstInstall.Focus(FocusState::Programmatic);
        else Composer().Focus(FocusState::Programmatic);
    }

    void ChatPanel::SetCalm(bool calm)
    {
        if (std::exchange(m_calm, calm) != calm) Arrange();
    }

    void ChatPanel::SetPlace(bool several, bool pinned, bool active, bool left, bool top)
    {
        Root().BorderThickness(Thickness{ left ? 1.0 : 0.0, top ? 1.0 : 0.0, 0, 0 });
        if (several == m_several && pinned == m_pinned && active == m_active) return;
        m_several = several;
        m_pinned = pinned;
        m_active = active;
        Arrange();
    }

    void ChatPanel::Arrange()
    {
        // Under a terminal its box stays at the bottom, without a greeting.
        bool empty = Empty() && Terminal.empty();
        // The left side has its name already, unless it is one of several.
        Heading().Visibility(m_several ? Visibility::Visible : Visibility::Collapsed);
        CloseButton().Visibility(m_pinned ? Visibility::Visible : Visibility::Collapsed);
        TitleText().Opacity(m_active ? 1 : 0.62);
        // As wide as the page's column, or the terminal above it; grows with its text.
        double wide = ((m_calm && Terminal.empty()) || empty ? 680.0 : 812.0) * ::Agentur::Native::TextScale::Chosen;
        Above().MaxWidth(wide);
        Waits().MaxWidth(wide);
        ShowStart();
        bool choosing = StartPlace().Visibility() == Visibility::Visible;
        StartAll().MaxWidth(560 * ::Agentur::Native::TextScale::Chosen);
        Greeting().Visibility(empty && !choosing ? Visibility::Visible : Visibility::Collapsed);
        Box().Visibility(choosing ? Visibility::Collapsed : Visibility::Visible);
        Below().Height(GridLength{ empty ? 1.0 : 0.0, GridUnitType::Star });
        Box().MaxWidth(wide);

        auto look = Value::MakeObject();
        look.Set(L"type", L"look");
        look.Set(L"calm", m_calm);
        Post(look);
        TellProgress();
    }

    void ChatPanel::TellProgress()
    {
        auto uses = Uses();
        {
            auto told = Value::MakeObject();
            told.Set(L"type", L"uses");
            auto all = Value::MakeObject();
            for (auto const& [item, use] : uses) all.Set(item, use);
            told.Set(L"uses", all);
            auto text = Core::Json::ToUtf8(Core::Json::WriteCompact(told));
            if (m_pageReady && std::exchange(m_uses, text) != text) Post(told);
        }
        auto status = Status();
        auto told = Value::MakeObject();
        told.Set(L"type", L"progress");
        // By another program too, as far as its file tells.
        bool working = m_state == L"working" || (status && Core::Json::IsSet(*status, L"elsewhereWorks"));
        bool comes = m_state == L"starting" || m_state == L"queued";
        told.Set(L"working", working || comes);
        if (comes) told.Set(L"text", m_state == L"queued" ? Strings::Get(L"StateQueued") : Strings::Format(L"StateStarting", { Who().Names.Agent }));
        else if (working)
        {
            auto began = status ? status->Find(L"since") : nullptr;
            auto since = began ? began->AsNumber().value_or(0) : 0;
            std::vector<Core::Chat::Item const*> all;
            for (auto const& id : m_order) all.push_back(&m_items[id]);
            auto progress = Core::Chat::ProgressOf(all, since, Words());
            told.Set(L"text", progress.Line);
            told.Set(L"steps", progress.Steps);
            // Only while they grow; then they are in the total.
            auto tokens = status ? status->Find(L"writing") : nullptr;
            if (auto written = tokens ? tokens->AsNumber().value_or(0) : 0; written >= 1) told.Set(L"tokens", Core::Chat::TokensRounded(written, Words().Say));
            told.Set(L"since", progress.Since);
            // The newest command in the foreground, as the line says.
            for (auto id = m_order.rbegin(); id != m_order.rend(); ++id)
                if (auto use = uses.find(*id); use != uses.end())
                    if (auto item = m_items.find(*id); item != m_items.end() && item->second.Kind == Core::Chat::Kind::Activity && item->second.State == Core::Chat::State::Running)
                    {
                        told.Set(L"use", use->second);
                        break;
                    }
        }
        if (auto item = Retry(); !item.empty()) told.Set(L"retry", item);
        auto text = Core::Json::ToUtf8(Core::Json::WriteCompact(told));
        if (m_pageReady && std::exchange(m_progress, text) != text) Post(told);
        TellTurns(working || comes);
    }

    std::map<std::wstring, Value> ChatPanel::Uses() const
    {
        std::map<std::wstring, Value> uses;
        if (!m_services) return uses;
        auto const& parts = m_services->Usage.Conversations;
        auto part = std::find_if(parts.begin(), parts.end(), [&](auto const& each) { return each.Id == m_id; });
        if (part == parts.end()) return uses;
        static double const memoryOfPc = ::Agentur::Native::Gauge::MemoryOfPc();
        auto words = Words();
        for (auto const& [item, step] : part->Steps)
        {
            // As in the title bar: percent of the whole PC, and what is not
            // known has no ring.
            auto rings = Value::MakeArray();
            auto ring = [&](std::wstring const& name, double percent)
            {
                if (percent < 0) return;
                auto one = Value::MakeObject();
                one.Set(L"name", name);
                one.Set(L"percent", std::clamp(percent, 0.0, 100.0));
                rings.Append(one);
            };
            ring(L"CPU", step.Cpu);
            ring(Strings::Get(L"MeterMemory"), memoryOfPc > 0 ? step.Memory * 100 / memoryOfPc : -1);
            ring(L"GPU", step.Gpu);
            auto use = Value::MakeObject();
            use.Set(L"rings", rings);
            use.Set(L"about", ::Agentur::Core::Usage::Line(step, words.Say));
            uses.emplace(item, std::move(use));
        }
        return uses;
    }

    std::wstring ChatPanel::Retry()
    {
        if (Running() || m_state == L"starting" || m_newer || ReadOnly()) return {};
        std::vector<Core::Chat::Item const*> all;
        for (auto const& id : m_order) all.push_back(&m_items[id]);
        return Core::Chat::CanRetry(all);
    }

    fire_and_forget ChatPanel::FindNamesAsync(std::vector<std::wstring> names)
    {
        auto status = Status();
        if (!status) co_return;
        auto strong = get_strong();
        auto folder = TextOf(*status, L"folder"), id = m_id;
        std::vector<Core::Chat::Item const*> all;
        for (auto const& each : m_order) all.push_back(&m_items[each]);
        std::vector<std::wstring> called;
        for (auto const& name : names) called.push_back(Core::Chat::FileCalled(all, name));
        apartment_context ui;
        co_await resume_background();
        auto places = Value::MakeObject();
        for (size_t i = 0; i < names.size(); ++i)
        {
            auto there = [&](std::wstring const& place) { return !place.empty() && ::Agentur::Native::Editor::IsThere(place, folder); };
            places.Set(names[i], there(names[i]) ? names[i] : there(called[i]) ? called[i] : std::wstring());
        }
        co_await ui;
        if (m_heard.empty() || id != m_id) co_return;
        auto told = Value::MakeObject();
        told.Set(L"type", L"places");
        told.Set(L"places", places);
        Post(told);
    }

    void ChatPanel::OpenFile(std::wstring const& place)
    {
        auto status = Status();
        if (!status) return;
        ::Agentur::FileView::Open(*m_services->Git, place, TextOf(*status, L"folder"), [weak = get_weak(), id = m_id](Value const& told)
        {
            if (auto self = weak.get(); self && !self->m_heard.empty() && self->m_id == id) self->Post(told);
        });
    }

    void ChatPanel::TellTurns(bool working)
    {
        if (!m_pageReady || (!m_turnsDue && m_turnsWorking == working)) return;
        m_turnsDue = false;
        m_turnsWorking = working;
        std::vector<Core::Chat::Item const*> all;
        for (auto const& id : m_order) all.push_back(&m_items[id]);
        auto told = Value::MakeObject();
        told.Set(L"type", L"turns");
        told.Set(L"turns", Core::Git::TurnChanges(all, !m_older, !working && !m_newer, Words()));
        auto text = Core::Json::ToUtf8(Core::Json::WriteCompact(told));
        if (std::exchange(m_turns, text) != text) Post(told);
    }

    bool ChatPanel::Empty() const
    {
        // It has a title from the first message on.
        auto status = Status();
        return status ? TextOf(*status, L"title").empty() : m_id.empty();
    }

    void ChatPanel::FillAgents(std::wstring const& folder)
    {
        AgentButton().Visibility(Empty() ? Visibility::Visible : Visibility::Collapsed);
        auto const& who = Who();
        AgentText().Text(who.Short);
        ToolTipService::SetToolTip(AgentButton(), box_value(who.Names.Agent));
        Automation::AutomationProperties::SetName(AgentButton(), Strings::Format(L"AgentPicker", { who.Names.Agent }));
        AgentMenu().Items().Clear();
        for (auto const& each : Core::Agents::All())
        {
            RadioMenuFlyoutItem item;
            item.Text(each.Names.Agent);
            item.GroupName(L"agent");
            item.IsChecked(each.Id == who.Id);
            item.Click([this, id = each.Id, folder](auto&&, auto&&)
            {
                auto message = Link::Make(Link::Type::NewConversation);
                message.Set(L"agent", id);
                message.Set(L"folder", folder);
                message.Set(L"quietly", Quick || !Terminal.empty());
                // Another agent for the terminal's, not for the empty chat.
                if (!Terminal.empty()) message.Set(L"terminal", Terminal);
                m_services->Send(message);
            });
            AgentMenu().Items().Append(item);
        }
    }

    bool ChatPanel::NoneThere() const
    {
        return m_services && !m_services->Agents.empty() &&
               std::all_of(m_services->Agents.begin(), m_services->Agents.end(), [](auto const& each) { return TextOf(each, L"state") == L"missing"; });
    }

    bool ChatPanel::ShowMissing(bool told)
    {
        auto const& who = Who();
        std::wstring lacks;
        // The page to choose one says it all.
        if (!Choosing())
        {
            if (told) lacks = L"missing";
            // Before anything is written, when there is nothing to answer it.
            else if (Empty())
                for (auto const& each : m_services->Agents)
                {
                    if (TextOf(each, L"id") != who.Id) continue;
                    bool in = Core::Json::IsSet(each, L"signedIn") || !TextOf(each, L"key").empty();
                    if (TextOf(each, L"state") == L"missing") lacks = L"missing";
                    // One that cannot say so is only asked for when it is new.
                    else if (TextOf(each, L"state") == L"there" && !in && (each.Find(L"signedIn") || Core::Json::IsSet(each, L"new"))) lacks = L"signIn";
                }
            if (!lacks.empty() && lacks != L"signIn" && Empty() && NoneThere()) lacks = L"none";
        }
        // Anew only when it differs: the button would lose the focus.
        auto now = lacks.empty() ? lacks : lacks + L"|" + who.Id;
        bool same = now == std::exchange(m_lacks, now) && (lacks.empty() || Problem().ActionButton());
        if (!same)
        {
            Problem().Title(lacks == L"signIn" ? winrt::hstring(who.Names.Agent) : winrt::hstring());
            Problem().ActionButton(nullptr);
        }
        if (lacks.empty()) return false;
        Problem().Message(lacks == L"none" ? Strings::Get(L"StartTitle") : lacks == L"signIn" ? Strings::Get(L"AgentSignedOut") : Strings::Format(L"NoAgent", { who.Names.Tool }));
        if (same) return true;
        Button there;
        there.Content(box_value(Strings::Get(lacks == L"signIn" ? L"AgentSignIn" : L"SetUpAgent")));
        if (lacks == L"signIn") there.Click([this, id = who.Id](auto&&, auto&&)
        {
            auto message = Link::Make(Link::Type::SetUpAgent);
            message.Set(L"agent", id);
            message.Set(L"what", L"signIn");
            m_services->Send(message);
        });
        else there.Click([this](auto&&, auto&&) { if (SetUp) SetUp(); });
        Problem().ActionButton(there);
        return true;
    }

    void ChatPanel::ShowStart()
    {
        bool on = Choosing();
        bool was = StartPlace().Visibility() == Visibility::Visible;
        if (on == was) return;
        bool focused = false;
        if (was)
            if (auto held = XamlRoot() ? Input::FocusManager::GetFocusedElement(XamlRoot()).try_as<DependencyObject>() : nullptr)
                for (; held && !focused; held = Media::VisualTreeHelper::GetParent(held)) focused = held == StartPlace().as<DependencyObject>();
        StartPlace().Visibility(on ? Visibility::Visible : Visibility::Collapsed);
        StartAgents().Children().Clear();
        m_firstInstall = nullptr;
        StartGoesOn().Visibility(Visibility::Collapsed);
        if (!on)
        {
            // From the button that is gone, to where the first message is written.
            if (focused) DispatcherQueue().TryEnqueue([weak = get_weak()] { if (auto self = weak.get(); self && !self->m_heard.empty()) self->FocusComposer(); });
            return;
        }
        StartTitle().Text(Strings::Get(L"StartTitle"));
        StartText().Text(Strings::Get(L"StartText"));
        StartGoesOn().Text(Strings::Get(L"StartGoesOn"));
        StartBlocked().Text(Strings::Get(L"StartBlocked"));
        auto look = [](wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Microsoft::UI::Xaml::Style>(); };
        for (auto const& agent : Core::Agents::All())
        {
            Grid row;
            row.Style(look(L"StartCard"));
            row.ColumnSpacing(16);
            ColumnDefinition wide, narrow;
            narrow.Width(GridLengthHelper::Auto());
            row.ColumnDefinitions().Append(wide);
            row.ColumnDefinitions().Append(narrow);
            StackPanel words;
            TextBlock name, about;
            name.Text(agent.Names.Agent);
            name.Style(look(L"StrongText"));
            about.Text(Strings::Get(agent.About.c_str()));
            about.Style(look(L"SecondaryCaption"));
            about.TextWrapping(TextWrapping::Wrap);
            HyperlinkButton elsewhere;
            elsewhere.Content(box_value(Strings::Get(L"AgentChoose")));
            elsewhere.Margin(Thickness{ -11, 0, 0, 0 });
            // All of them look alike to who cannot see the row.
            Automation::AutomationProperties::SetName(elsewhere, Strings::Get(L"AgentChoose") + L", " + agent.Names.Agent);
            elsewhere.Click([this, id = agent.Id](auto&&, auto&&) { if (FindProgram) FindProgram(id); });
            words.Children().Append(name);
            words.Children().Append(about);
            words.Children().Append(elsewhere);
            row.Children().Append(words);
            Button install;
            install.Content(box_value(Strings::Get(L"AgentInstall")));
            install.VerticalAlignment(VerticalAlignment::Center);
            Automation::AutomationProperties::SetName(install, Strings::Get(L"AgentInstall") + L", " + agent.Names.Agent);
            install.Click([this, id = agent.Id](auto&&, auto&&) { Install(id); });
            Grid::SetColumn(install, 1);
            row.Children().Append(install);
            if (!m_firstInstall) m_firstInstall = install;
            StartAgents().Children().Append(row);
        }
    }

    void ChatPanel::Install(std::wstring const& agent)
    {
        auto message = Link::Make(Link::Type::SetUpAgent);
        message.Set(L"agent", agent);
        message.Set(L"what", L"install");
        m_services->Send(message);
        // It can be pressed again: the terminal may have been closed.
        StartGoesOn().Visibility(Visibility::Visible);
    }

    void ChatPanel::ShowTokens(Value const* status)
    {
        // Only while the agent here writes; another program's tells nothing of it.
        bool working = status && TextOf(*status, L"state") == L"working";
        if (!working || std::exchange(m_speedOf, m_id) != m_id) m_speed.Clear();
        if (!working) m_speedOf.clear();
        // The graph goes on while it is open, as Task Manager's does.
        if (m_second) working || m_paceOpen || m_subAgentsOpen ? m_second.Start() : m_second.Stop();
        auto now = static_cast<double>(GetTickCount64()) / 1000;
        if (working)
        {
            auto writing = status->Find(L"writing");
            m_speed.Take(now, writing ? writing->AsNumber().value_or(0) : 0);
        }
        auto speed = std::round(m_speed.PerSecond(now));
        if (std::exchange(m_paceOf, m_id) != m_id) m_pace.Clear();
        m_pace.Add(static_cast<long long>(now), m_speed.PerSecond(now));
        if (m_paceOpen) ShowPace();
        auto input = status ? status->Find(L"input") : nullptr, output = status ? status->Find(L"output") : nullptr;
        bool counted = input && output && output->AsNumber().value_or(0) > 0;
        TokensButton().Visibility((counted || speed >= 1) && Tokens && !m_several && Terminal.empty() ? Visibility::Visible : Visibility::Collapsed);
        if (!counted && speed < 1) return;
        auto words = Words();
        std::wstring shown, told, named = Strings::Get(L"TokenUse");
        if (counted)
        {
            auto written = Core::Chat::TokensText(output->AsNumber().value_or(0), words.Say);
            shown = Core::Chat::TokensRounded(output->AsNumber().value_or(0), words.Say);
            told = Strings::Get(L"TokensOutput") + L": " + written + L"\n" + Strings::Get(L"TokensInput") + L": " + Core::Chat::TokensText(input->AsNumber().value_or(0), words.Say);
            named += L", " + written;
        }
        if (speed >= 1)
        {
            auto pace = Strings::Get(L"TokensNow") + L": " + Core::Chat::TokensText(speed, words.Say);
            shown += (shown.empty() ? L"" : L" \x00B7 ") + Strings::Format(L"TokensPerSecond", { Core::Chat::Grouped(speed) });
            told += (told.empty() ? L"" : L"\n") + pace;
            named += L", " + pace;
        }
        TokensText().Text(shown);
        ToolTipService::SetToolTip(TokensButton(), box_value(told));
        Automation::AutomationProperties::SetName(TokensButton(), named);
    }

    void ChatPanel::ShowPace()
    {
        using namespace Microsoft::UI::Xaml::Media;
        using Core::Chat::Pace;
        auto const& values = m_pace.Values();
        // Within the border, the newest at the right.
        double const width = 318, height = 108;
        auto top = Pace::Top(m_pace.Highest());
        auto step = width / (Pace::Length - 1);
        auto first = width - step * (values.size() ? values.size() - 1 : 0);
        PointCollection line, area;
        for (size_t i = 0; i < values.size(); ++i)
        {
            Windows::Foundation::Point point{ static_cast<float>(first + step * i), static_cast<float>(height - (std::min)(values[i] / top, 1.0) * height) };
            line.Append(point);
            area.Append(point);
        }
        if (!values.empty())
        {
            area.Append({ static_cast<float>(width), static_cast<float>(height) });
            area.Append({ static_cast<float>(first), static_cast<float>(height) });
        }
        PaceLine().Points(line);
        PaceArea().Points(area);

        // Ten columns of six seconds that move to the left with the time, and
        // four rows.
        GeometryGroup grid;
        auto across = [&](double x1, double y1, double x2, double y2)
        {
            LineGeometry each;
            each.StartPoint({ static_cast<float>(x1), static_cast<float>(y1) });
            each.EndPoint({ static_cast<float>(x2), static_cast<float>(y2) });
            grid.Children().Append(each);
        };
        for (int row = 1; row < 4; ++row) across(0, height * row / 4, width, height * row / 4);
        for (auto x = width - step * (m_pace.Last() % 6); x > 0; x -= step * 6)
            if (x < width) across(x, 0, x, height);
        PaceGrid().Data(grid);

        auto per = [](double value) { return Strings::Format(L"TokensPerSecond", { Core::Chat::Grouped(std::round(value)) }); };
        auto now = values.empty() ? 0 : values.back();
        PaceTop().Text(per(top));
        PaceNow().Text(per(now));
        PaceHighest().Text(per(m_pace.Highest()));
        PaceAverage().Text(per(m_pace.Average()));
        Automation::AutomationProperties::SetName(PaceGraph(), Strings::Get(L"TokensGraph") + L", " + PaceSpan().Text() + L". " +
            Strings::Get(L"TokensCurrent") + L": " + per(now) + L", " + Strings::Get(L"TokensHighest") + L": " + per(m_pace.Highest()) + L", " +
            Strings::Get(L"TokensAverage") + L": " + per(m_pace.Average()));
    }

    void ChatPanel::Refresh()
    {
        auto status = Status();
        if (!status)
        {
            if (!m_id.empty() || !m_services) return;
            m_state.clear();
            m_filled.clear();
            m_offer.clear();
            ShowOffer();
            GreetingText().Text(Strings::Get(L"Greeting"));
            ModelButton().Visibility(Visibility::Collapsed);
            ModeButton().Visibility(Visibility::Collapsed);
            Problem().Severity(InfoBarSeverity::Warning);
            Problem().IsOpen(ShowMissing(false));
            Composer().IsEnabled(true);
            ShowContext();
            ShowRemote(nullptr);
            ShowSubAgents();
            FillAgents({});
            TitleText().Text(Title());
            ShowTokens(nullptr);
            ShowWaits(nullptr);
            Arrange();
            UpdateButton();
            return;
        }
        auto title = TextOf(*status, L"title"), folder = TextOf(*status, L"folder");
        auto const& names = Who().Names;
        TitleText().Text(Title());
        ShowWaits(status);
        ShowTokens(status);
        // C:\ itself has no name.
        auto project = Strings::Project(folder);
        GreetingText().Text(folder.empty() ? Strings::Get(L"Greeting") : Strings::Format(L"GreetingIn", { project.empty() ? folder : project }));

        m_offer = ReadOnly() ? std::wstring() : TextOf(*status, L"suggested");
        ShowOffer();
        auto before = std::exchange(m_state, TextOf(*status, L"state"));
        Arrange();
        ShowTalk();
        if (before == L"working" && m_state == L"idle")
        {
            // For Narrator: that the answer is there, not every piece of it.
            auto spoken = Value::MakeObject();
            spoken.Set(L"type", L"speak");
            spoken.Set(L"text", Core::Json::IsSet(*status, L"failed") ? Strings::Get(L"StateFailed") : Strings::Format(L"StateDone", { names.Agent }));
            Post(spoken);
        }

        bool missing = ShowMissing(TextOf(*status, L"problem") == L"noAgent");
        bool gone = TextOf(*status, L"problem") == L"noFolder", elsewhere = Core::Json::IsSet(*status, L"elsewhere");
        if (gone) Problem().Message(Strings::Get(L"NoFolder"));
        else if (elsewhere) Problem().Message(Strings::Get(Core::Json::IsSet(*status, L"canFollow") ? L"Elsewhere" : L"ElsewhereUnread"));
        Problem().Severity(elsewhere && !gone && !missing ? InfoBarSeverity::Informational : InfoBarSeverity::Warning);
        bool ranOut = !gone && !elsewhere && TextOf(*status, L"problem") == L"memoryLimit";
        long long of = 0;
        if (ranOut)
        {
            auto number = status->Find(L"project");
            of = number ? static_cast<long long>(number->AsNumber().value_or(0)) : 0;
            for (auto const& each : m_services->Projects)
                if (each.Id == of) Problem().Message(Strings::Format(L"MemoryReached", { std::to_wstring(each.MemoryLimit) }));
        }
        bool copies = elsewhere && !gone && Core::Json::IsSet(*status, L"canCopy");
        if (!missing && (!copies || ranOut)) Problem().ActionButton(nullptr);
        if (ranOut)
        {
            Button change;
            change.Content(box_value(Strings::Get(L"LimitsChange")));
            change.Click([this, of](auto&&, auto&&) { if (Limits) Limits(of); });
            Problem().ActionButton(change);
        }
        else if (copies && !missing && !Problem().ActionButton())
        {
            Button copy;
            copy.Content(box_value(Strings::Get(L"ContinueInCopy")));
            copy.Click([this](auto&&, auto&&) { Tell(Link::Type::Copy); });
            Problem().ActionButton(copy);
        }
        Problem().IsOpen(missing || gone || elsewhere || ranOut);
        Composer().IsEnabled(!ReadOnly());
        // Another program's mode is not known.
        ModeButton().Visibility(!ReadOnly() && m_modes.size() > 1 ? Visibility::Visible : Visibility::Collapsed);
        ShowContext();
        ShowRemote(status);
        ShowSubAgents();

        // Only when it differs: filling a list closes it in the user's hand.
        auto model = TextOf(*status, L"model");
        auto models = status->Find(L"models"), modes = status->Find(L"modes");
        auto always = m_services->Settings.Models.find(TextOf(*status, L"agent"));
        auto fill = m_id + (always == m_services->Settings.Models.end() ? L"" : L"|" + always->second.Model + L"|" + always->second.Effort) + L"|" + TextOf(*status, L"agent") + L"|" + title + L"|" + folder + L"|" + model + L"|" + TextOf(*status, L"effort") + (m_warm ? L"|warm|" : L"|") + (models ? Core::Json::WriteCompact(*models) : L"") + L"|" + TextOf(*status, L"mode") + (modes ? Core::Json::WriteCompact(*modes) : L"");
        if (Core::Json::ToUtf8(fill) == m_filled)
        {
            UpdateButton();
            return;
        }
        m_filled = Core::Json::ToUtf8(fill);
        m_filling = true;
        FillModels(*status);
        FillModes(*status);
        FillAgents(folder);
        m_filling = false;
        UpdateButton();
    }

    void ChatPanel::FillModels(Value const& status)
    {
        auto model = TextOf(status, L"model"), effort = TextOf(status, L"effort");
        if (model.empty()) model = L"default";
        auto models = status.Find(L"models");
        Value const* current = nullptr;
        ModelMenu().Items().Clear();
        auto add = [&](std::wstring const& text, wchar_t const* group, bool chosen, wchar_t const* type, wchar_t const* name, std::wstring const& value)
        {
            RadioMenuFlyoutItem item;
            item.Text(text);
            item.GroupName(group);
            item.IsChecked(chosen);
            item.Click([this, type, name, value](auto&&, auto&&) { Tell(type, { { name, value } }); });
            ModelMenu().Items().Append(item);
        };
        if (m_warm)
        {
            auto context = status.Find(L"context");
            MenuFlyoutItem price;
            price.Text(Strings::Get(context && Core::Json::IsSet(*context, L"byUse") ? L"ChangeCosts" : L"ChangeLimit"));
            price.IsEnabled(false);
            ModelMenu().Items().Append(price);
            ModelMenu().Items().Append(MenuFlyoutSeparator());
        }
        if (models)
            for (auto const& each : models->Items())
            {
                auto value = TextOf(each, L"value");
                if (value == model) current = &each;
                add(TextOf(each, L"name"), L"model", value == model, Link::Type::SetModel, L"model", value);
            }
        ModelButton().Visibility(current ? Visibility::Visible : Visibility::Collapsed);
        if (!current) return;

        std::wstring effortName;
        // "Default" says which one it is, if another entry has its name.
        auto text = TextOf(*current, L"name");
        if (model == L"default")
            for (auto const& each : models->Items())
                if (TextOf(each, L"value") != model && TextOf(each, L"resolved") == TextOf(*current, L"resolved")) text = TextOf(each, L"name");

        if (auto efforts = current->Find(L"efforts"); efforts && !efforts->Items().empty())
        {
            ModelMenu().Items().Append(MenuFlyoutSeparator());
            MenuFlyoutItem title;
            title.Text(Strings::Get(L"EffortTitle"));
            title.IsEnabled(false);
            ModelMenu().Items().Append(title);
            for (auto const& each : efforts->Items())
            {
                auto level = each.AsString().value_or(L"");
                add(Strings::Effort(level), L"effort", level == effort, Link::Type::SetEffort, L"effort", level);
            }
            if (!effort.empty()) effortName = Strings::Effort(effort);
        }

        // Taken away again by choosing it once more.
        ::Agentur::Core::AppSettings::ModelChoice now{ model, effortName.empty() ? L"" : effort };
        auto agent = TextOf(status, L"agent");
        auto const& chosen = m_services->Settings.Models;
        auto at = chosen.find(agent);
        ToggleMenuFlyoutItem always;
        always.Text(Strings::Get(L"ModelForNew"));
        always.IsChecked(at != chosen.end() && at->second == now);
        always.Click([this, agent, now](IInspectable const& sender, auto&&)
        {
            if (sender.as<ToggleMenuFlyoutItem>().IsChecked()) m_services->Settings.Models[agent] = now;
            else m_services->Settings.Models.erase(agent);
            m_services->SaveSettings();
            m_services->SettingsChanged();
        });
        ModelMenu().Items().Append(MenuFlyoutSeparator());
        ModelMenu().Items().Append(always);

        ModelName().Text(text);
        ModelEffort().Text(effortName.empty() ? L"" : L"  " + effortName);
        if (!effortName.empty()) text += L" \x00B7 " + effortName;
        ToolTipService::SetToolTip(ModelButton(), box_value(text));
        Automation::AutomationProperties::SetName(ModelButton(), Strings::Format(L"ModelAndEffort", { text }));
    }

    // ---------------------------------------------------- what it asks about

    namespace
    {
        FontIcon Sign(wchar_t const* glyph, double size)
        {
            FontIcon icon;
            icon.Glyph(glyph);
            icon.FontSize(size);
            icon.Style(Application::Current().Resources().Lookup(box_value(L"SecondaryIcon")).as<Microsoft::UI::Xaml::Style>());
            return icon;
        }

        /// The message box's icons have the text's colour, and not colours of their own.
        FontIcon Plain(wchar_t const* glyph, double size)
        {
            FontIcon icon;
            icon.Glyph(glyph);
            icon.FontSize(size);
            return icon;
        }

        constexpr wchar_t AsksNothing[] = L"bypassPermissions";

        struct ModeLook
        {
            std::wstring Name, Text;
            wchar_t const* Icon;
        };

        ModeLook LookOf(std::pair<std::wstring, std::wstring> const& mode)
        {
            constexpr struct { wchar_t const *Value, *Name, *Text, *Icon; } known[]{
                { L"default", L"ModeManual", L"ModeManualText", L"\xE9CE" }, { L"acceptEdits", L"ModeEdits", L"ModeEditsText", L"\xE70F" },
                { L"plan", L"ModePlan", L"ModePlanText", L"\xE8FD" }, { L"auto", L"ModeAuto", L"ModeAutoText", L"\xE945" },
                { AsksNothing, L"ModeBypass", L"ModeBypassText", L"\xE785" } };
            for (auto const& each : known)
                if (mode.first == each.Value) return { Strings::Get(each.Name), Strings::Get(each.Text), each.Icon };
            return { mode.second.empty() ? Core::Chat::Humanize(mode.first) : mode.second, {}, L"\xE9E9" };
        }
    }

    void ChatPanel::FillModes(Value const& status)
    {
        m_mode = TextOf(status, L"mode");
        if (m_mode.empty() || m_mode == L"manual") m_mode = L"default";
        m_modes.clear();
        if (auto modes = status.Find(L"modes"))
            for (auto const& each : modes->Items()) m_modes.emplace_back(TextOf(each, L"value"), TextOf(each, L"name"));
        if (std::none_of(m_modes.begin(), m_modes.end(), [&](auto const& each) { return each.first == m_mode; })) m_modes.emplace_back(m_mode, L"");
        ModeButton().Visibility(!ReadOnly() && m_modes.size() > 1 ? Visibility::Visible : Visibility::Collapsed);
        ShowMode();
    }

    void ChatPanel::ShowJoin()
    {
        // The task list stands on the box when nothing is between them: then
        // the box's top edge is the line under it, and its top corners are square.
        bool joined = m_todo && !Folded() && Waits().Visibility() == Visibility::Collapsed;
        Box().CornerRadius(joined ? Microsoft::UI::Xaml::CornerRadius{ 0, 0, 8, 8 } : Microsoft::UI::Xaml::CornerRadius{ 8, 8, 8, 8 });
        if (std::exchange(m_joined, joined) == joined || !m_pageReady) return;
        auto told = Value::MakeObject();
        told.Set(L"type", L"joined");
        told.Set(L"on", joined);
        Post(told);
    }

    void ChatPanel::ShowEdge()
    {
        // Red when the agent does much without asking, as in Claude Code.
        bool unasked = ModeButton().Visibility() == Visibility::Visible && (m_mode == L"bypassPermissions" || m_mode == L"auto");
        auto look = Application::Current().Resources().Lookup(box_value(!m_focused ? L"BoxEdge" : unasked ? L"BoxEdgeUnasked" : L"BoxEdgeWriting")).as<Microsoft::UI::Xaml::Style>();
        if (Box().Style() != look) Box().Style(look);
        auto put = [&](FrameworkElement const& on, wchar_t const* asked, wchar_t const* not_asked)
        {
            auto style = Application::Current().Resources().Lookup(box_value(unasked ? not_asked : asked)).as<Microsoft::UI::Xaml::Style>();
            if (on && on.Style() != style) on.Style(style);
        };
        put(SendFill(), L"SendFill", L"SendFillUnasked");
        put(SendButton().Content().try_as<FrameworkElement>(), L"SendIcon", L"SendIconUnasked");
    }

    void ChatPanel::ShowMode()
    {
        ShowEdge();
        ModeList().Items().Clear();
        for (auto const& mode : m_modes)
        {
            auto look = LookOf(mode);
            bool chosen = mode.first == m_mode;
            Grid row;
            row.ColumnSpacing(12);
            for (auto width : { GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star), GridLengthHelper::Auto() })
            {
                ColumnDefinition column;
                column.Width(width);
                row.ColumnDefinitions().Append(column);
            }
            auto icon = Plain(look.Icon, 18);
            row.Children().Append(icon);
            StackPanel words;
            words.VerticalAlignment(VerticalAlignment::Center);
            TextBlock name;
            name.Text(look.Name);
            words.Children().Append(name);
            if (!look.Text.empty())
            {
                TextBlock text;
                text.Text(look.Text);
                text.TextWrapping(TextWrapping::Wrap);
                text.Style(Application::Current().Resources().Lookup(box_value(L"SecondaryCaption")).as<Microsoft::UI::Xaml::Style>());
                words.Children().Append(text);
            }
            Grid::SetColumn(words, 1);
            row.Children().Append(words);
            if (chosen)
            {
                auto check = Sign(L"\xE73E", 14);
                Grid::SetColumn(check, 2);
                row.Children().Append(check);

                ModeIcon().Glyph(look.Icon);
                ModeText().Text(look.Name);
                ToolTipService::SetToolTip(ModeButton(), box_value(look.Text.empty() ? look.Name : look.Text));
                Automation::AutomationProperties::SetName(ModeButton(), Strings::Format(L"ModeIs", { look.Name }));
            }
            Automation::AutomationProperties::SetName(row, look.Text.empty() ? look.Name : look.Name + L". " + look.Text);
            ModeList().Items().Append(row);
            if (chosen) ModeList().SelectedIndex(static_cast<int>(ModeList().Items().Size()) - 1);
        }
    }

    void ChatPanel::ChooseMode(std::wstring const& mode)
    {
        if (mode == m_mode || ReadOnly()) return;
        // At once, so that the next Shift+Tab goes on from here.
        m_mode = mode;
        m_filled.clear();
        ShowMode();
        Tell(Link::Type::SetMode, { { L"mode", mode } });
    }

    void ChatPanel::OnModeClicked(IInspectable const&, ItemClickEventArgs const& e)
    {
        uint32_t index = 0;
        if (!ModeList().Items().IndexOf(e.ClickedItem(), index) || index >= m_modes.size()) return;
        auto mode = m_modes[index].first;
        ModeMenu().Hide();
        ChooseMode(mode);
    }

    void ChatPanel::NextMode()
    {
        if (ReadOnly() || ModeButton().Visibility() != Visibility::Visible) return;
        auto at = std::find_if(m_modes.begin(), m_modes.end(), [&](auto const& each) { return each.first == m_mode; });
        for (size_t tried = 0; tried < m_modes.size(); ++tried)
        {
            if (at == m_modes.end() || ++at == m_modes.end()) at = m_modes.begin();
            if (at->first != AsksNothing) break;
        }
        ChooseMode(std::wstring(at->first));
        // The focus is elsewhere, so Narrator would not know.
        if (auto peer = Automation::Peers::FrameworkElementAutomationPeer::FromElement(Composer()))
            peer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::Other, Automation::Peers::AutomationNotificationProcessing::MostRecent,
                                        Automation::AutomationProperties::GetName(ModeButton()), L"mode");
    }

    bool ChatPanel::ReadOnly() const
    {
        auto status = Status();
        return status && (Core::Json::IsSet(*status, L"elsewhere") || TextOf(*status, L"problem") == L"noFolder");
    }

    void ChatPanel::ShowContext()
    {
        auto status = Status();
        auto stored = status ? status->Find(L"context") : nullptr;
        auto context = stored ? Core::Chat::Context::FromJson(*stored) : Core::Chat::Context{};
        auto words = Core::Chat::Tell(context, Core::Time::Now(),
            [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); });
        CacheLeft().Visibility(words.Until.empty() ? Visibility::Collapsed : Visibility::Visible);
        if (!words.Until.empty())
        {
            CacheMinutes().Text(words.Left);
            bool over = words.Left.empty();
            CacheMinutes().Visibility(over ? Visibility::Collapsed : Visibility::Visible);
            CacheIcon().Opacity(over ? 0.35 : 1);
            auto name = over ? words.Until : std::wstring(ContextUntilText().Text()) + L" " + words.Until;
            ToolTipService::SetToolTip(CacheLeft(), box_value(name));
            Automation::AutomationProperties::SetName(CacheMinutes(), name);
            Automation::AutomationProperties::SetName(CacheIcon(), over ? name : std::wstring());
        }
        ContextButton().Visibility(words.Percent < 0 ? Visibility::Collapsed : Visibility::Visible);
        if (words.Percent >= 0)
        {
            auto percent = std::to_wstring(words.Percent);
            ContextRing().Value(words.Percent);
            auto look = Application::Current().Resources().Lookup(box_value(words.Percent >= 80 ? L"RingHigh" : L"Ring")).as<Microsoft::UI::Xaml::Style>();
            if (ContextRing().Style() != look) ContextRing().Style(look);
            auto name = words.Amount.empty() ? Strings::Get(L"ContextTitle") : Strings::Format(L"ContextUsed", { percent });
            ToolTipService::SetToolTip(ContextButton(), box_value(name));
            Automation::AutomationProperties::SetName(ContextButton(), name);
            ContextPercent().Text(words.Amount.empty() ? L"" : percent + L" %");
            ContextAmount().Text(words.Amount.empty() ? Strings::Get(L"ContextLater") : words.Amount);
            ContextUntil().Text(words.Until);
            ContextUntilText().Visibility(words.Until.empty() ? Visibility::Collapsed : Visibility::Visible);
        }
        if (std::exchange(m_warm, words.Warm) != words.Warm && status) FillModels(*status);
    }

    void ChatPanel::ShowRemote(Value const* status)
    {
        auto phone = status ? TextOf(*status, L"phone") : std::wstring();
        RemoteTag().Visibility(phone.empty() ? Visibility::Collapsed : Visibility::Visible);
        if (phone.empty()) return;
        auto url = TextOf(*status, L"phoneUrl");
        // Only when it differs: filling a menu closes it in the user's hand.
        auto fill = phone + L"|" + url;
        if (std::exchange(m_remote, fill) == fill) return;
        RemoteText().Text(Strings::Get(L"PhoneTag"));
        RemoteTag().Opacity(phone == L"on" ? 1 : 0.6);
        auto tip = Strings::Get(L"PhoneOn");
        ToolTipService::SetToolTip(RemoteTag(), box_value(tip));
        Automation::AutomationProperties::SetName(RemoteTag(), tip);
        RemoteMenu().Items().Clear();
        auto add = [&](wchar_t const* text, std::function<void()> what)
        {
            MenuFlyoutItem each;
            each.Text(Strings::Get(text));
            each.Click([what = std::move(what)](auto&&, auto&&) { what(); });
            RemoteMenu().Items().Append(each);
        };
        if (!url.empty())
        {
            add(L"PhoneOpen", [url] { ::Agentur::Native::Editor::OpenLink(url); });
            add(L"PhoneCopy", [url]
            {
                Windows::ApplicationModel::DataTransfer::DataPackage package;
                package.SetText(url);
                Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(package);
            });
            RemoteMenu().Items().Append(MenuFlyoutSeparator());
        }
        add(L"PhoneCommandOff", [this] { if (Reach) Reach(false); });
    }

    void ChatPanel::ShowSubAgents()
    {
        std::vector<Core::Chat::Item const*> all;
        for (auto const& id : m_order)
            if (auto item = m_items.find(id); item != m_items.end()) all.push_back(&item->second);
        auto agents = Core::Chat::SubAgentsOf(all, Words());
        auto running = std::count_if(agents.begin(), agents.end(), [](auto const& each) { return each.Running(); });
        AgentsTag().Visibility(running ? Visibility::Visible : Visibility::Collapsed);
        // It stood on the tag, which has gone.
        if (!running && m_subAgentsOpen) AgentsFlyout().Hide();
        if (agents == m_subAgents) return;
        m_subAgents = std::move(agents);
        auto count = std::to_wstring(running);
        AgentsText().Text(Strings::Format(running == 1 ? L"SubAgentsOne" : L"SubAgentsMany", { count }));
        auto tip = Strings::Format(running == 1 ? L"SubAgentsRunningOne" : L"SubAgentsRunningMany", { count });
        ToolTipService::SetToolTip(AgentsTag(), box_value(tip));
        Automation::AutomationProperties::SetName(AgentsTag(), tip);
        if (m_subAgentsOpen) FillSubAgents();
    }

    void ChatPanel::FillSubAgents()
    {
        AgentsHeading().Text(Strings::Get(L"SubAgentsHeading"));
        auto now = Core::Time::Now();
        auto clock = [](double milliseconds)
        {
            auto seconds = static_cast<long long>((std::max)(0.0, milliseconds) / 1000);
            auto two = [](long long n) { return (n < 10 ? L"0" : L"") + std::to_wstring(n); };
            auto hours = seconds / 3600, minutes = seconds / 60 % 60;
            return (hours ? std::to_wstring(hours) + L":" + two(minutes) : std::to_wstring(minutes)) + L":" + two(seconds % 60);
        };
        auto caption = Application::Current().Resources().Lookup(box_value(L"SecondaryCaption")).as<Microsoft::UI::Xaml::Style>();
        auto line = [&](std::wstring const& text, Microsoft::UI::Xaml::Style const& style)
        {
            TextBlock block;
            block.Text(text);
            block.TextTrimming(TextTrimming::CharacterEllipsis);
            block.TextWrapping(TextWrapping::NoWrap);
            if (style) block.Style(style);
            return block;
        };

        // Again each second while open. A row stays, with the focus and its
        // ring turning, while only its words change.
        auto items = AgentsList().Items();
        while (items.Size() > m_subAgents.size()) items.RemoveAtEnd();
        for (size_t i = 0; i < m_subAgents.size(); ++i)
        {
            auto const& agent = m_subAgents[i];
            using Core::Chat::State;
            bool failed = agent.State == State::Failed;
            std::wstring state = Strings::Get(agent.Running() ? L"StateWorking" : agent.State == State::Done ? L"ToastDone" : failed ? L"Failed" : L"Stopped");
            std::vector<std::wstring> about;
            if (!agent.Type.empty()) about.push_back(agent.Type);
            if (agent.Background) about.push_back(Strings::Get(L"InBackground"));
            if (agent.Steps) about.push_back(Strings::Format(agent.Steps == 1 ? L"WorkStepsOne" : L"WorkStepsMany", { std::to_wstring(agent.Steps) }));
            if (agent.Started > 0) about.push_back(clock((agent.Ended > 0 ? agent.Ended : now) - agent.Started));
            if (!agent.Running()) about.push_back(state);
            std::wstring joined;
            for (auto const& each : about) joined += (joined.empty() ? L"" : L" \x00B7 ") + each;
            std::vector<std::wstring> texts{ agent.Name };
            if (!joined.empty()) texts.push_back(joined);
            if (!agent.Doing.empty()) texts.push_back(agent.Doing);

            // The sign, the call and Stop: what makes it another row.
            bool stops = agent.Running() && agent.Background && !agent.Task.empty();
            auto key = agent.Id + L"|" + state + (stops ? L"|stop" : L"");
            auto row = i < items.Size() ? items.GetAt(static_cast<uint32_t>(i)).try_as<Grid>() : nullptr;
            if (!row || unbox_value_or<hstring>(row.Tag(), L"") != key)
            {
                Grid made;
                made.Tag(box_value(key));
                made.ColumnSpacing(12);
                for (auto width : { GridLengthHelper::Auto(), GridLengthHelper::FromValueAndType(1, GridUnitType::Star), GridLengthHelper::Auto() })
                {
                    ColumnDefinition column;
                    column.Width(width);
                    made.ColumnDefinitions().Append(column);
                }
                FrameworkElement sign{ nullptr };
                if (agent.Running())
                {
                    ProgressRing ring;
                    ring.Width(16);
                    ring.Height(16);
                    ring.MinWidth(16);
                    ring.MinHeight(16);
                    ring.IsActive(true);
                    ring.IsTabStop(false);
                    sign = ring;
                }
                else sign = Sign(agent.State == State::Done ? L"\xE73E" : failed ? L"\xE783" : L"\xE71A", 14);
                sign.VerticalAlignment(VerticalAlignment::Top);
                sign.Margin(Thickness{ 0, 2, 0, 0 });
                Automation::AutomationProperties::SetAccessibilityView(sign, Automation::Peers::AccessibilityView::Raw);
                made.Children().Append(sign);
                StackPanel words;
                words.Spacing(2);
                Grid::SetColumn(words, 1);
                made.Children().Append(words);
                // As on its card: one in the background goes on until stopped.
                if (stops)
                {
                    Button stop;
                    stop.Content(box_value(Strings::Get(L"PageStop")));
                    stop.VerticalAlignment(VerticalAlignment::Center);
                    stop.Click([this, task = agent.Task](IInspectable const& sender, auto&&)
                    {
                        sender.as<Button>().IsEnabled(false);
                        Tell(Link::Type::StopTask, { { L"item", task } });
                    });
                    Grid::SetColumn(stop, 2);
                    made.Children().Append(stop);
                }
                if (row) items.SetAt(static_cast<uint32_t>(i), made);
                else items.Append(made);
                row = made;
            }
            auto lines = row.Children().GetAt(1).as<StackPanel>().Children();
            while (lines.Size() > texts.size()) lines.RemoveAtEnd();
            for (size_t n = 0; n < texts.size(); ++n)
            {
                if (n < lines.Size())
                {
                    auto block = lines.GetAt(static_cast<uint32_t>(n)).as<TextBlock>();
                    if (block.Text() != texts[n]) block.Text(texts[n]);
                }
                // The name, and under it in grey what else there is.
                else lines.Append(line(texts[n], n == 0 ? nullptr : caption));
            }

            std::wstring name = agent.Name + L". " + state;
            if (!joined.empty()) name += L". " + joined;
            if (!agent.Doing.empty()) name += L". " + agent.Doing;
            Automation::AutomationProperties::SetName(row, name);
            ToolTipService::SetToolTip(row, box_value(agent.Name));
        }
    }

    void ChatPanel::OnSubAgentClicked(IInspectable const&, ItemClickEventArgs const& e)
    {
        uint32_t index = 0;
        if (!AgentsList().Items().IndexOf(e.ClickedItem(), index) || index >= m_subAgents.size()) return;
        AgentsFlyout().Hide();
        // Where its call stands in the chat, marked for a moment.
        auto place = Value::MakeObject();
        place.Set(L"type", L"place");
        place.Set(L"id", m_subAgents[index].Id);
        Post(place);
    }

    void ChatPanel::UpdateButton()
    {
        bool has = HasText() || !m_attached.empty();
        bool stops = Running() && !has;
        bool waits = Running() && has && (!m_attached.empty() || !Asking());
        std::wstring name = stops ? L"stop" : waits ? L"later" : L"send";
        if (std::exchange(m_sendIcon, name) != name)
            SendButton().Content(Plain(stops ? L"\xE71A" : waits ? L"\xE823" : L"\xE74A", 16));
        ShowEdge();
        bool can = !ReadOnly() && (stops || has);
        SendButton().IsEnabled(can);
        Send().Opacity(can ? 1 : 0.45);
        auto tip = Strings::Get(stops ? L"StopTip" : waits ? L"QueueTip" : L"SendTip");
        ToolTipService::SetToolTip(SendButton(), box_value(tip));
        Automation::AutomationProperties::SetName(SendButton(), tip);
    }

    void ChatPanel::Submit()
    {
        std::wstring text(Composer().Text());
        // A TextBox ends its lines with \r alone.
        std::replace(text.begin(), text.end(), L'\r', L'\n');
        Core::TrimEnd(text);
        if (m_preparing)
        {
            m_sendWhenReady = true;
            return;
        }
        if (text.empty() && m_attached.empty()) return;
        HideSuggestions();
        if (m_id.empty())
        {
            m_sendWhenBegun = true;
            if (BeginIn) BeginIn({});
            return;
        }
        if (!Terminal.empty()) Remember(text);
        // Under a terminal, a command goes to its shell, as typed there; not
        // an answer to what the agent asks, but with "!" also then.
        if (m_attached.empty() && ToShell && IsForShell(text) && (text.starts_with(L"!") || !((m_state == L"working" || m_state == L"waiting") && Asking())))
        {
            ToShell(text);
            SetWritten({});
            KeepDraft();
            return;
        }
        if (auto status = Status(); m_attached.empty() && Reach && ::Agentur::Phone::IsCommand(text) && Core::Json::IsSet(*status, L"canPhone"))
        {
            SetWritten({});
            KeepDraft();
            return Reach(TextOf(*status, L"phone").empty());
        }

        if (auto asking = m_attached.empty() && (m_state == L"working" || m_state == L"waiting") ? Asking() : nullptr)
        {
            // Words instead of a choice.
            auto answer = Value::MakeObject();
            if (asking->Name == L"ExitPlanMode")
            {
                answer.Set(L"choice", L"keep");
                answer.Set(L"text", text);
            }
            else if (asking->Name == L"elicitation")
            {
                auto content = Value::MakeObject();
                content.Set(AskedField(*asking), text);
                answer.Set(L"choice", L"accept");
                answer.Set(L"content", content);
            }
            else answer.Set(L"response", text);
            Tell(Link::Type::Answer, { { L"item", asking->Id }, { L"answer", answer } });
        }
        // While a turn runs, the host has it wait until that is over.
        else Tell(Link::Type::Say, { { L"text", text }, { L"files", ::Agentur::Core::Agents::Message::ToJson(m_attached) } });
        SetWritten({});
        KeepDraft();
    }

    std::vector<std::wstring> ChatPanel::Sent() const
    {
        std::vector<std::wstring> sent;
        for (auto const& id : m_order)
        {
            auto at = m_items.find(id);
            if (at == m_items.end() || at->second.Kind != Core::Chat::Kind::User || !at->second.Parent.empty()) continue;
            auto text = at->second.Text;
            Core::TrimEnd(text);
            if (!text.empty() && (sent.empty() || sent.back() != text)) sent.push_back(std::move(text));
        }
        return sent;
    }

    bool ChatPanel::Recall(int by)
    {
        if (ReadOnly()) return false;
        // Words of their own are not to be lost: only an empty box, or one
        // as it was brought back.
        bool recalling = m_recall > 0 && Composer().Text() == m_recalled;
        if (!recalling && (by > 0 || !Composer().Text().empty())) return false;
        auto sent = Sent();
        if (sent.empty()) return false;
        int back = (recalling ? m_recall : 0) - by;
        // At the oldest it stays there.
        if (back > static_cast<int>(sent.size())) return true;
        m_recall = back;
        auto text = back > 0 ? sent[sent.size() - static_cast<size_t>(back)] : std::wstring();
        m_put = text;
        Put(text, text.size());
        m_recalled = std::wstring(Composer().Text());
        return true;
    }

    void ChatPanel::OnSend(IInspectable const&, RoutedEventArgs const&)
    {
        if (Running() && !HasText() && m_attached.empty()) Tell(Link::Type::Stop);
        else Submit();
        FocusComposer();
    }

    void ChatPanel::OnTextChanged(IInspectable const&, TextChangedEventArgs const&) 
    {
        UpdateButton();
        ShowOffer();
        ShowSuggestions();
        if (!Terminal.empty()) ShowShell();
        // The agent can start meanwhile; under a terminal not for a command.
        std::wstring words(Composer().Text());
        bool toAgent = Terminal.empty() || (words.find(L' ') != std::wstring::npos && !IsForShell(words));
        if (toAgent && !m_id.empty() && m_typedIn != m_id && HasText() && Composer().Text() != m_put && !ReadOnly())
        {
            m_typedIn = m_id;
            Tell(Link::Type::Typing);
        }
        if (!m_written) return;
        m_written.Stop();
        m_written.Start();
    }

    void ChatPanel::OnComposerKey(IInspectable const&, Input::KeyRoutedEventArgs const& e)
    {
        using Windows::System::VirtualKey;
        auto key = e.Key();
        bool shift = GetKeyState(VK_SHIFT) < 0, control = GetKeyState(VK_CONTROL) < 0;
        if (((control && key == VirtualKey::V) || (shift && key == VirtualKey::Insert)) && HoldsFiles())
        {
            e.Handled(true);
            PasteAsync();
            return;
        }
        if (!Terminal.empty() && ShellKey(key, shift, control))
        {
            e.Handled(true);
            return;
        }
        // Before the suggestions: a command brought back opens them.
        if ((key == VirtualKey::Up || key == VirtualKey::Down) && !shift && !control && GetKeyState(VK_MENU) >= 0 && Recall(key == VirtualKey::Up ? -1 : 1))
        {
            e.Handled(true);
            return;
        }
        if (Suggest().IsOpen() && !control)
        {
            bool ours = true;
            if (key == VirtualKey::Up) MoveSuggestion(-1);
            else if (key == VirtualKey::Down) MoveSuggestion(1);
            else if (key == VirtualKey::Escape)
            {
                m_dismissed = m_writing.From;
                HideSuggestions();
            }
            else if (key == VirtualKey::Tab && !shift) ChooseSuggestion(SuggestList().SelectedIndex());
            // A command written out is sent.
            else if (key == VirtualKey::Enter && !shift && (m_completing || m_suggested[static_cast<size_t>((std::max)(0, SuggestList().SelectedIndex()))] != m_writing.Query))
                ChooseSuggestion(SuggestList().SelectedIndex());
            else ours = false;
            if (ours)
            {
                e.Handled(true);
                return;
            }
        }
        if ((key == VirtualKey::Tab || key == VirtualKey::Right) && !shift && !control && !m_offer.empty() && Composer().Text().empty())
        {
            // To be read, and changed or sent.
            e.Handled(true);
            Put(m_offer, m_offer.size());
            return;
        }
        if (key == VirtualKey::Tab && shift && !control && ModeButton().Visibility() == Visibility::Visible)
        {
            e.Handled(true);
            NextMode();
            return;
        }
        if (key != VirtualKey::Enter || shift) return;
        e.Handled(true);
        Submit();
    }

    // --------------------------------------------- pictures and files with it

    namespace
    {
        constexpr size_t MostAttached = 10;

        Button Small(wchar_t const* glyph, std::wstring const& name, std::function<void()> what)
        {
            Button button;
            button.Style(Application::Current().Resources().Lookup(box_value(L"SubtleButton")).as<Microsoft::UI::Xaml::Style>());
            button.Width(28);
            button.Height(28);
            button.Content(Sign(glyph, 12));
            ToolTipService::SetToolTip(button, box_value(name));
            Automation::AutomationProperties::SetName(button, name);
            button.Click([what = std::move(what)](auto&&, auto&&) { what(); });
            return button;
        }

        bool IsOurs(std::wstring const& path) { return path.starts_with(Core::AppSettings::AttachmentsDirectory() + L"\\"); }
    }

    fire_and_forget ChatPanel::AttachAsync(std::vector<std::wstring> paths)
    {
        auto strong = get_strong();
        apartment_context ui;
        auto key = DraftKey();
        auto id = m_id;
        if (ReadOnly()) co_return;
        ++m_preparing;
        co_await resume_background();
        std::vector<Core::Agents::Attached> ready;
        for (auto const& path : paths)
        {
            if (path.empty()) continue;
            auto name = Core::Chat::FileName(path);
            auto picture = ::Agentur::Native::Pictures::IsPicture(path) ? ::Agentur::Native::Pictures::Prepare(path) : std::nullopt;
            // Pasted: only a copy for this.
            if (IsOurs(path)) DeleteFileW(path.c_str());
            if (picture) ready.push_back({ name, *picture, true });
            else if (!IsOurs(path)) ready.push_back({ name, path });
        }
        co_await ui;
        --m_preparing;
        if (m_heard.empty()) co_return;
        // The user may have gone on to another conversation, or this one was
        // new and its first message has been sent since.
        bool here = key == DraftKey() || (!id.empty() && id == m_id);
        auto& files = here ? m_attached : m_services->Drafts[key].Files;
        for (auto& file : ready)
        {
            bool there = !file.Picture && std::any_of(files.begin(), files.end(), [&](auto const& each) { return each.Path == file.Path; });
            if (!there && files.size() < MostAttached) files.push_back(std::move(file));
            else if (file.Picture) DeleteFileW(file.Path.c_str());
        }
        if (!here) co_return;
        ShowAttached();
        KeepDraft();
        if (!m_preparing && std::exchange(m_sendWhenReady, false)) Submit();
        else FocusComposer();
    }

    void ChatPanel::ShowAttached()
    {
        Attached().Children().Clear();
        AttachedArea().Visibility(m_attached.empty() ? Visibility::Collapsed : Visibility::Visible);
        auto look = [](wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Microsoft::UI::Xaml::Style>(); };
        for (auto const& file : m_attached)
        {
            Border card;
            card.Style(look(L"AttachedCard"));
            StackPanel line;
            line.Orientation(Orientation::Horizontal);
            line.Spacing(8);
            if (file.Picture)
            {
                Media::Imaging::BitmapImage source;
                source.DecodePixelHeight(96);
                // The file may be taken away while it is shown.
                source.CreateOptions(Media::Imaging::BitmapCreateOptions::IgnoreImageCache);
                source.UriSource(Windows::Foundation::Uri(L"file:///" + file.Path));
                Image picture;
                picture.Source(source);
                picture.Height(48);
                picture.MaxWidth(120);
                line.Children().Append(picture);
            }
            else
            {
                auto icon = Plain(L"\xE8A5", 16);
                line.Children().Append(icon);
                TextBlock name;
                name.Text(file.Name);
                name.MaxWidth(180);
                name.TextTrimming(TextTrimming::CharacterEllipsis);
                name.VerticalAlignment(VerticalAlignment::Center);
                line.Children().Append(name);
                ToolTipService::SetToolTip(card, box_value(file.Path));
            }
            auto remove = Small(L"\xE711", Strings::Format(L"AttachRemove", { file.Name }), [this, path = file.Path]
            {
                std::erase_if(m_attached, [&](auto const& each) { return each.Path == path; });
                if (IsOurs(path)) DeleteFileW(path.c_str());
                ShowAttached();
                KeepDraft();
                FocusComposer();
            });
            remove.VerticalAlignment(VerticalAlignment::Center);
            line.Children().Append(remove);
            card.Child(line);
            Attached().Children().Append(card);
        }
        UpdateButton();
    }

    void ChatPanel::OnAttach(IInspectable const&, RoutedEventArgs const&)
    {
        com_ptr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) return;
        FILEOPENDIALOGOPTIONS options{};
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        com_ptr<IShellItemArray> chosen;
        DWORD count = 0;
        auto window = Microsoft::UI::GetWindowFromWindowId(XamlRoot().ContentIslandEnvironment().AppWindowId());
        if (dialog->Show(window) != S_OK || FAILED(dialog->GetResults(chosen.put())) || FAILED(chosen->GetCount(&count))) return;
        std::vector<std::wstring> paths;
        for (DWORD i = 0; i < count; ++i)
        {
            com_ptr<IShellItem> each;
            PWSTR path{};
            if (FAILED(chosen->GetItemAt(i, each.put())) || FAILED(each->GetDisplayName(SIGDN_FILESYSPATH, &path))) continue;
            paths.emplace_back(path);
            CoTaskMemFree(path);
        }
        AttachAsync(std::move(paths));
    }

    void ChatPanel::OnDictate(IInspectable const&, RoutedEventArgs const&)
    {
        // Windows has no call that opens voice typing, so press its keys, Win+H, with
        // the caret back in the box: what is said is typed where it stands.
        if (!Composer().Focus(FocusState::Programmatic)) return;
        INPUT keys[4]{};
        WORD const order[4] = { VK_LWIN, 'H', 'H', VK_LWIN };
        for (int i = 0; i < 4; ++i)
        {
            keys[i].type = INPUT_KEYBOARD;
            keys[i].ki.wVk = order[i];
            if (i >= 2) keys[i].ki.dwFlags = KEYEVENTF_KEYUP;
        }
        keys[0].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        keys[3].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        SendInput(4, keys, sizeof(INPUT));
    }

    void ChatPanel::OnDraggedOver(IInspectable const&, DragEventArgs const& e)
    {
        using namespace Windows::ApplicationModel::DataTransfer;
        if (ReadOnly() || !e.DataView().Contains(StandardDataFormats::StorageItems())) return;
        e.AcceptedOperation(DataPackageOperation::Copy);
        e.DragUIOverride().Caption(Strings::Get(L"DropHere"));
        e.Handled(true);
    }

    namespace
    {
        std::vector<std::wstring> PathsOf(Windows::Foundation::Collections::IVectorView<Windows::Storage::IStorageItem> const& items)
        {
            std::vector<std::wstring> paths;
            for (auto const& item : items) paths.emplace_back(item.Path());
            return paths;
        }
    }

    fire_and_forget ChatPanel::OnDropped(IInspectable const&, DragEventArgs const& e)
    {
        using namespace Windows::ApplicationModel::DataTransfer;
        if (!e.DataView().Contains(StandardDataFormats::StorageItems())) co_return;
        auto strong = get_strong();
        e.Handled(true);
        try
        {
            AttachAsync(PathsOf(co_await e.DataView().GetStorageItemsAsync()));
        }
        catch (hresult_error const& error)
        {
            ::Agentur::Trace::Log(L"chat: could not take what was dropped: " + std::wstring(error.message()));
        }
    }

    bool ChatPanel::HoldsFiles()
    {
        using namespace Windows::ApplicationModel::DataTransfer;
        try
        {
            auto held = Clipboard::GetContent();
            // What is copied in Word is a picture too.
            return held.Contains(StandardDataFormats::StorageItems()) || (held.Contains(StandardDataFormats::Bitmap()) && !held.Contains(StandardDataFormats::Text()));
        }
        catch (hresult_error const&)
        {
            // Another program has it open.
            return false;
        }
    }

    fire_and_forget ChatPanel::PasteAsync()
    {
        using namespace Windows::ApplicationModel::DataTransfer;
        using namespace Windows::Storage::Streams;
        auto strong = get_strong();
        try
        {
            auto held = Clipboard::GetContent();
            if (held.Contains(StandardDataFormats::StorageItems()))
            {
                AttachAsync(PathsOf(co_await held.GetStorageItemsAsync()));
                co_return;
            }
            auto stream = co_await (co_await held.GetBitmapAsync()).OpenReadAsync();
            Buffer bytes(static_cast<uint32_t>(stream.Size()));
            co_await stream.ReadAsync(bytes, bytes.Capacity(), InputStreamOptions::None);
            auto path = ::Agentur::Native::Pictures::NewPath(L".bmp");
            std::ofstream(path, std::ios::binary).write(reinterpret_cast<char const*>(bytes.data()), bytes.Length());
            AttachAsync({ path });
        }
        catch (hresult_error const& e)
        {
            ::Agentur::Trace::Log(L"chat: could not paste: " + std::wstring(e.message()));
        }
    }

    // --------------------------------------------------- waiting for their turn

    bool ChatPanel::PressSendNow()
    {
        if (Waits().Children().Size() < 2) return false;
        auto buttons = Waits().Children().GetAt(1).as<Border>().Child().as<Grid>().Children().GetAt(1).as<StackPanel>().Children();
        auto first = buttons.GetAt(0).as<Button>();
        if (Automation::AutomationProperties::GetName(first) != Strings::Get(L"WaitSendNow")) return false;
        Automation::Peers::ButtonAutomationPeer(first).Invoke();
        return true;
    }

    void ChatPanel::ShowWaits(Value const* status)
    {
        auto waits = status ? status->Find(L"waits") : nullptr;
        bool held = status && Core::Json::IsSet(*status, L"held");
        // The agent can read it in the turn that is running.
        bool gives = status && Core::Json::IsSet(*status, L"gives");
        auto atWork = status ? status->Find(L"atWork") : nullptr;
        auto shown = waits ? Core::Json::ToUtf8(Core::Json::WriteCompact(*waits)) + (held ? "h" : "") + (gives ? "g" : "") + (atWork ? std::to_string(atWork->AsInt().value_or(0)) : "") : std::string();
        if (shown == m_waitsShown) return;
        m_waitsShown = shown;
        while (Waits().Children().Size() > 1) Waits().Children().RemoveAtEnd();
        Waits().Visibility(waits ? Visibility::Visible : Visibility::Collapsed);
        ShowJoin();
        if (!waits) return;
        auto working = atWork ? atWork->AsInt().value_or(0) : 0;
        WaitsText().Text(held      ? Strings::Get(L"WaitsHeld")
                         : working ? Strings::Format(working == 1 ? L"QueuedOne" : L"QueuedMany", { std::to_wstring(working) })
                                   : Strings::Get(L"WaitsAfter"));
        auto look = [](wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Microsoft::UI::Xaml::Style>(); };
        // Those sent meanwhile are not opened again.
        std::erase_if(m_waitsOpen, [&](std::wstring const& id)
        {
            return std::none_of(waits->Items().begin(), waits->Items().end(), [&](auto const& each) { return Core::Agents::Message::FromJson(each).Id == id; });
        });
        for (auto const& each : waits->Items())
        {
            auto message = Core::Agents::Message::FromJson(each);
            // Closed: one line. Open: all of it, as written, with its pictures
            // and the names of its other files.
            auto text = message.Text;
            std::replace_if(text.begin(), text.end(), [](wchar_t c) { return c == L'\n' || c == L'\r' || c == L'\t'; }, L' ');
            if (message.Files.size() == 1) text += (text.empty() ? L"" : L" \x00B7 ") + message.Files[0].Name;
            else if (!message.Files.empty()) text += (text.empty() ? L"" : L" \x00B7 ") + Strings::Format(L"WaitFiles", { std::to_wstring(message.Files.size()) });
            auto whole = message.Text;
            std::replace(whole.begin(), whole.end(), L'\r', L'\n');
            for (auto const& file : message.Files)
                if (!file.Picture) whole += (whole.empty() ? L"" : L"\n") + file.Name;
            Border card;
            card.Style(look(L"AttachedCard"));
            Grid line;
            ColumnDefinition wide, narrow;
            wide.Width(GridLength{ 1, GridUnitType::Star });
            narrow.Width(GridLength{ 0, GridUnitType::Auto });
            line.ColumnDefinitions().Append(wide);
            line.ColumnDefinitions().Append(narrow);
            StackPanel left;
            TextBlock words;
            left.Children().Append(words);
            // Made when it is first opened, not for each one that waits.
            StackPanel pictures;
            pictures.Spacing(8);
            pictures.Margin(Thickness{ 0, 4, 0, 8 });
            pictures.Visibility(Visibility::Collapsed);
            left.Children().Append(pictures);
            StackPanel buttons;
            buttons.Orientation(Orientation::Horizontal);
            std::vector<std::wstring> shown;
            for (auto const& file : message.Files)
                if (file.Picture && !file.Path.empty()) shown.push_back(file.Path);
            auto show = [left, words, pictures, buttons, text, whole, shown, tip = message.Text](bool open)
            {
                left.VerticalAlignment(open ? VerticalAlignment::Top : VerticalAlignment::Center);
                if (open && pictures.Children().Size() == 0)
                    for (auto const& path : shown)
                    {
                        Media::Imaging::BitmapImage source;
                        source.DecodePixelHeight(320);
                        // The file may be taken away while it is shown.
                        source.CreateOptions(Media::Imaging::BitmapCreateOptions::IgnoreImageCache);
                        source.UriSource(Windows::Foundation::Uri(L"file:///" + path));
                        Image picture;
                        picture.Source(source);
                        picture.MaxHeight(160);
                        picture.Stretch(Media::Stretch::Uniform);
                        picture.HorizontalAlignment(HorizontalAlignment::Left);
                        pictures.Children().Append(picture);
                    }
                pictures.Visibility(open && !shown.empty() ? Visibility::Visible : Visibility::Collapsed);
                words.Visibility(open && whole.empty() ? Visibility::Collapsed : Visibility::Visible);
                words.Text(open ? whole : text);
                words.TextWrapping(open ? TextWrapping::Wrap : TextWrapping::NoWrap);
                words.TextTrimming(open ? TextTrimming::None : TextTrimming::CharacterEllipsis);
                words.Margin(open ? Thickness{ 0, 4, 0, 4 } : Thickness{});
                words.VerticalAlignment(open ? VerticalAlignment::Top : VerticalAlignment::Center);
                buttons.VerticalAlignment(open ? VerticalAlignment::Top : VerticalAlignment::Center);
                ToolTipService::SetToolTip(words, open ? nullptr : box_value(tip));
            };
            show(m_waitsOpen.contains(message.Id));
            // A click on it opens it, and another closes it; the buttons keep
            // their own clicks.
            card.Tapped([this, show, id = message.Id](auto&&, Input::TappedRoutedEventArgs const& e)
            {
                bool open = !m_waitsOpen.contains(id);
                if (open) m_waitsOpen.insert(id);
                else m_waitsOpen.erase(id);
                show(open);
                e.Handled(true);
            });
            line.Children().Append(left);
            if (held || gives) buttons.Children().Append(Small(L"\xE724", Strings::Get(L"WaitSendNow"), [this, id = message.Id] { Tell(Link::Type::SendWaiting, { { L"message", id } }); }));
            buttons.Children().Append(Small(L"\xE70F", Strings::Get(L"WaitEdit"), [this, message]
            {
                Tell(Link::Type::TakeBack, { { L"message", message.Id }, { L"keep", true } });
                // Before what is being written, if anything is.
                auto written = Written();
                if (!written.Text.empty()) written.Text = L"\r" + written.Text;
                written.Text = message.Text + written.Text;
                written.Files.insert(written.Files.begin(), message.Files.begin(), message.Files.end());
                SetWritten(written);
                KeepDraft();
                FocusComposer();
            }));
            buttons.Children().Append(Small(L"\xE711", Strings::Get(L"WaitRemove"), [this, id = message.Id]
            {
                Tell(Link::Type::TakeBack, { { L"message", id } });
                FocusComposer();
            }));
            Grid::SetColumn(buttons, 1);
            line.Children().Append(buttons);
            card.Child(line);
            Waits().Children().Append(card);
        }
    }

    // ------------------------------------------------------ after "/" and "@"

    void ChatPanel::OnComposerLeft(IInspectable const&, RoutedEventArgs const&) { HideSuggestions(); }

    void ChatPanel::HideSuggestions()
    {
        m_completing = false;
        if (Suggest().IsOpen()) Suggest().IsOpen(false);
    }

    void ChatPanel::ShowSuggestions()
    {
        ShowGhost();
        if (!m_services || !Composer().IsEnabled() || Composer().SelectionLength()) return HideSuggestions();
        using Kind = Core::Chat::Writing::Kind;
        m_writing = Core::Chat::WritingAt(Composer().Text(), static_cast<size_t>(Composer().SelectionStart()));
        if (m_writing.Is == Kind::Nothing) m_dismissed = SIZE_MAX;
        auto status = Status();
        if (m_writing.Is == Kind::Nothing || m_dismissed == m_writing.From || !status) return HideSuggestions();

        std::vector<Offered> rows;
        std::vector<std::wstring> suggested;
        if (m_writing.Is == Kind::Command)
        {
            auto commands = m_services->Commands[m_id];
            // The agent does not list it, because it is not for its terminal.
            if (Core::Json::IsSet(*status, L"canPhone") && std::none_of(commands.begin(), commands.end(), [](auto const& each) { return each.Name == L"rc"; }))
                commands.push_back({ L"rc", Strings::Get(TextOf(*status, L"phone").empty() ? L"PhoneCommand" : L"PhoneCommandOff"), {} });
            for (auto const& each : Core::Chat::FindCommands(commands, m_writing.Query))
            {
                suggested.push_back(each.Name);
                rows.push_back({ L"/" + each.Name + (each.Hint.empty() ? L"" : L" " + each.Hint), each.Description, L"\xE756" });
            }
        }
        else
        {
            auto folder = TextOf(*status, L"folder");
            if (m_filesOf != folder || GetTickCount64() - m_filesAt > 15'000) FindFilesAsync(folder);
            if (m_filesOf == folder)
                for (auto const& path : Core::Chat::FindFiles(m_files, m_writing.Query))
                {
                    suggested.push_back(path);
                    auto slash = path.find_last_of(L'/');
                    rows.push_back({ slash == std::wstring::npos ? path : path.substr(slash + 1), slash == std::wstring::npos ? L"" : path.substr(0, slash), L"\xE8A5" });
                }
        }
        if (rows.empty()) return HideSuggestions();
        m_completing = false;
        if (Suggest().IsOpen() && suggested == m_suggested) return;
        OpenSuggestions(rows, std::move(suggested), Strings::Get(m_writing.Is == Kind::Command ? L"SuggestCommands" : L"SuggestFiles"), m_writing.Is == Kind::Command ? 220 : 280);
    }

    void ChatPanel::OpenSuggestions(std::vector<Offered> const& rows, std::vector<std::wstring> suggested, std::wstring const& listName, double wide)
    {
        m_suggested = std::move(suggested);

        auto look = [](wchar_t const* name) { return Application::Current().Resources().Lookup(box_value(name)).as<Microsoft::UI::Xaml::Style>(); };
        auto items = single_threaded_vector<IInspectable>();
        for (auto const& [name, about, glyph] : rows)
        {
            Grid row;
            row.ColumnSpacing(10);
            for (auto width : { GridLength{ 0, GridUnitType::Auto }, GridLength{ 0, GridUnitType::Auto }, GridLength{ 1, GridUnitType::Star } })
            {
                ColumnDefinition column;
                column.Width(width);
                row.ColumnDefinitions().Append(column);
            }
            auto icon = Plain(glyph, 16);
            row.Children().Append(icon);
            TextBlock first;
            first.Text(name);
            first.MaxWidth(wide);
            first.TextTrimming(TextTrimming::CharacterEllipsis);
            Grid::SetColumn(first, 1);
            row.Children().Append(first);
            TextBlock second;
            // One line of it: some are pages long.
            second.Text(about.substr(0, about.find_first_of(L"\r\n")).substr(0, 200));
            second.Style(look(L"SecondaryCaption"));
            second.TextTrimming(TextTrimming::CharacterEllipsis);
            second.TextWrapping(TextWrapping::NoWrap);
            second.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(second, 2);
            row.Children().Append(second);
            Automation::AutomationProperties::SetName(row, name + (about.empty() ? L"" : L", " + std::wstring(second.Text())));
            items.Append(row);
        }
        SuggestBox().RequestedTheme(ActualTheme());
        Automation::AutomationProperties::SetName(SuggestList(), listName);
        SuggestList().ItemsSource(items);
        Suggest().XamlRoot(XamlRoot());
        // The quick window is too low for it.
        if (Quick && Suggest().ShouldConstrainToRootBounds()) Suggest().ShouldConstrainToRootBounds(false);
        Suggest().IsOpen(true);
        MoveSuggestion(0);
    }

    void ChatPanel::MoveSuggestion(int by)
    {
        auto count = static_cast<int>(m_suggested.size());
        if (!count) return;
        auto index = by ? (SuggestList().SelectedIndex() + by + count) % count : 0;
        SuggestList().SelectedIndex(index);
        SuggestList().ScrollIntoView(SuggestList().SelectedItem());
        // The focus is elsewhere, so Narrator would not know.
        if (auto peer = Automation::Peers::FrameworkElementAutomationPeer::FromElement(Composer()))
            peer.RaiseNotificationEvent(Automation::Peers::AutomationNotificationKind::Other, Automation::Peers::AutomationNotificationProcessing::MostRecent,
                                        Automation::AutomationProperties::GetName(SuggestList().SelectedItem().as<Grid>()), L"suggestion");
    }

    void ChatPanel::OnSuggestionClicked(IInspectable const&, ItemClickEventArgs const& e)
    {
        uint32_t index = 0;
        if (SuggestList().Items().IndexOf(e.ClickedItem(), index)) ChooseSuggestion(static_cast<int>(index));
    }

    void ChatPanel::ChooseSuggestion(int index)
    {
        if (index < 0 || static_cast<size_t>(index) >= m_suggested.size()) return;
        if (m_completing)
        {
            std::wstring text(Composer().Text());
            auto chosen = m_suggested[static_cast<size_t>(index)];
            auto from = (std::min)(m_completeFrom, text.size());
            text.replace(from, m_completeLength, chosen);
            HideSuggestions();
            Put(text, from + chosen.size());
            FocusComposer();
            return;
        }
        auto written = Core::Chat::Choose(Composer().Text(), m_writing, m_suggested[static_cast<size_t>(index)]);
        HideSuggestions();
        Put(written.Text, written.Caret);
        FocusComposer();
    }

    fire_and_forget ChatPanel::FindFilesAsync(std::wstring folder)
    {
        if (std::exchange(m_finding, true)) co_return;
        auto strong = get_strong();
        apartment_context ui;
        co_await resume_background();
        auto began = GetTickCount64();
        auto files = ::Agentur::Native::Files::List(folder);
        ::Agentur::Trace::Log(L"files: " + std::to_wstring(files.size()) + L" in " + std::to_wstring(GetTickCount64() - began) + L" ms");
        co_await ui;
        m_finding = false;
        m_files = std::move(files);
        m_filesOf = folder;
        m_filesAt = GetTickCount64();
        if (!m_heard.empty() && Composer().FocusState() != FocusState::Unfocused) ShowSuggestions();
    }
}
