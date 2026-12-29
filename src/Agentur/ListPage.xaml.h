#pragma once

#include <functional>
#include "ListPage.g.h"
#include "Json.h"

namespace winrt::Agentur::implementation
{
    /// Shows what Core has worded (Tasks/View, Chat/Permissions) in the page
    /// Chat\list.js. What the lines are, only its owner knows.
    struct ListPage : ListPageT<ListPage>
    {
        ListPage() = default;
        void InitializeComponent();

        using Value = ::Agentur::Core::Json::Value;
        /// view: { groups: [{ name, rows, more? }], nothing?, note? }.
        void Show(std::wstring const& title, Value const& view);
        /// What is under a line: { blocks, link?, button? }.
        void Tell(std::wstring const& key, Value const& details);
        /// A file, over the page: what FileView::Open sends.
        void ShowFile(Value const& opened) { Post(opened); }
        void Leave();
        /// The text size from Settings, when it changes.
        void ShowSize();
        void FocusPage() { Page().Focus(Microsoft::UI::Xaml::FocusState::Programmatic); }

        /// A line is open, and what is under it is wanted. Again after each
        /// Show, for all that are still open.
        std::function<void(std::wstring const& key)> Open;
        /// The link and the button under a line.
        std::function<void(std::wstring const& key)> Link, Button;
        /// Keys pressed in the page that are the window's.
        std::function<void(std::wstring const&)> Key;

        /// For the probe.
        Microsoft::UI::Xaml::Controls::WebView2 View() { return Page(); }

    private:
        fire_and_forget StartPage();
        void OnPageMessage(std::wstring const& json);
        void Post(Value const& message);

        Value m_view;
        bool m_pageReady{ false }, m_left{ false };
    };
}

namespace winrt::Agentur::factory_implementation
{
    struct ListPage : ListPageT<ListPage, implementation::ListPage>
    {
    };
}
