#include "pch.h"
#include "ListPage.xaml.h"
#if __has_include("ListPage.g.cpp")
#include "ListPage.g.cpp"
#endif
#include <winrt/Microsoft.Web.WebView2.Core.h>
#include "FileView.h"
#include "Native/Editor.h"
#include "Native/TextScale.h"
#include "Strings.h"
#include "Trace.h"
#include "WebPage.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using ::Agentur::Core::Json::TextOf;
namespace Strings = ::Agentur::Strings;

namespace winrt::Agentur::implementation
{
    void ListPage::InitializeComponent()
    {
        ListPageT::InitializeComponent();
        ActualThemeChanged([this](auto&&, auto&&) { ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark); });
        // White until it has been drawn, otherwise.
        ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark);
        StartPage();
    }

    fire_and_forget ListPage::StartPage()
    {
        auto strong = get_strong();
        using namespace Microsoft::Web::WebView2::Core;
        if (!co_await ::Agentur::WebPage::StartAsync(Page(), [this] { return m_left; })) co_return;
        auto core = Page().CoreWebView2();
        core.WebMessageReceived([weak = get_weak()](CoreWebView2 const&, CoreWebView2WebMessageReceivedEventArgs const& args)
        {
            auto self = weak.get();
            if (self && std::wstring_view(args.Source()).starts_with(::Agentur::WebPage::Origin)) self->OnPageMessage(std::wstring(args.WebMessageAsJson()));
        });
        core.ContextMenuRequested([](CoreWebView2 const&, CoreWebView2ContextMenuRequestedEventArgs const& args)
        {
            auto items = args.MenuItems();
            for (uint32_t i = items.Size(); i-- > 0;)
                if (auto name = items.GetAt(i).Name(); name != L"copy" && name != L"selectAll") items.RemoveAt(i);
            if (!items.Size()) args.Handled(true);
        });
        core.ProcessFailed([weak = get_weak()](CoreWebView2 const& sender, CoreWebView2ProcessFailedEventArgs const& args)
        {
            ::Agentur::Trace::Log(L"list: the page failed (" + std::to_wstring(static_cast<int>(args.ProcessFailedKind())) + L")");
            if (args.ProcessFailedKind() != CoreWebView2ProcessFailedKind::RenderProcessExited) return;
            if (auto self = weak.get()) self->m_pageReady = false;
            sender.Reload();
        });
        ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark);
        core.Navigate(std::wstring(::Agentur::WebPage::Origin) + L"list.html");
    }

    void ListPage::Leave()
    {
        m_left = true;
        m_pageReady = false;
        Page().Close();
        Open = Link = Button = Key = nullptr;
        Terminal = nullptr;
        Ready = nullptr;
    }

    void ListPage::Show(std::wstring const& title, Value const& view)
    {
        // A terminal's page has none: the terminal takes all of it.
        TitleText().Text(title);
        TitleText().Visibility(title.empty() ? Visibility::Collapsed : Visibility::Visible);
        auto message = view;
        message.Set(L"type", L"view");
        // Every ten seconds, and mostly the same.
        if (::Agentur::Core::Json::WriteCompact(message) == ::Agentur::Core::Json::WriteCompact(m_view)) return;
        m_view = message;
        Post(m_view);
    }

    void ListPage::Tell(std::wstring const& key, Value const& details)
    {
        auto message = details;
        message.Set(L"type", L"details");
        message.Set(L"key", key);
        Post(message);
    }

    void ListPage::ShowSize()
    {
        if (m_pageReady) Post(::Agentur::Native::TextScale::Message(XamlRoot()));
    }

    void ListPage::Post(Value const& message)
    {
        if (m_pageReady) Page().CoreWebView2().PostWebMessageAsJson(::Agentur::Core::Json::WriteCompact(message));
    }

    void ListPage::OnPageMessage(std::wstring const& json)
    {
        auto message = ::Agentur::Core::Json::Parse(json);
        if (!message || m_left) return;
        auto type = TextOf(*message, L"type"), key = TextOf(*message, L"key");
        if (type == L"ready")
        {
            m_pageReady = true;
            auto texts = Value::MakeObject();
            texts.Set(L"PageShowAll", Strings::Get(L"PageShowAll"));
            for (auto key : ::Agentur::FileView::Texts) texts.Set(key, Strings::Get(key));
            auto hello = Value::MakeObject();
            hello.Set(L"type", L"texts");
            hello.Set(L"texts", texts);
            hello.Set(L"lang", Strings::Language());
            ::Agentur::Native::TextScale::Tell(hello, XamlRoot());
            Post(hello);
            if (!m_view.IsNull()) Post(m_view);
            if (Ready) Ready();
        }
        else if (type == L"open" && Open) Open(key);
        else if (type == L"under" && Link) Link(key);
        else if (type == L"button" && Button) Button(key);
        // In a description that somebody wrote: only to the web.
        else if (type == L"link") ::Agentur::Native::Editor::OpenLink(TextOf(*message, L"url"));
        else if (type == L"key" && Key) Key(key);
        else if ((type == L"terminalInput" || type == L"terminalSize" || type == L"terminalTyped" || type == L"terminalIdle") && Terminal) Terminal(type, *message);
        else if (type == L"edit") ::Agentur::FileView::Edit(TextOf(*message, L"path"));
    }
}
