#include "pch.h"
#include "MainWindow.xaml.h"
#include "Strings.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Strings = ::Agentur::Strings;
namespace Ui = ::Agentur::Core::Ui;

// The lines between the parts of the window that can be dragged: the left
// side's edge, Changes' edge, and those between chats side by side. Each is a
// Splitter over the line the parts draw themselves.
namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr double LeastPane = 200, MostPane = 1000, DefaultPane = 300;
        /// What the content keeps beside the left side.
        constexpr double LeastContent = 480;
        /// What a chat keeps when the line beside it is dragged.
        constexpr double LeastChatWide = 300, LeastChatHigh = 200;
    }

    // ------------------------------------------------------- the left side

    void MainWindow::PlacePaneSplitter()
    {
        bool beside = Nav().DisplayMode() == NavigationViewDisplayMode::Expanded && Nav().IsPaneOpen();
        PaneSplitter().Visibility(beside ? Visibility::Visible : Visibility::Collapsed);
        PaneSplitter().Margin(Thickness{ Nav().OpenPaneLength() - 4, 0, 0, 0 });
    }

    void MainWindow::OnPaneSizing(Agentur::Splitter const&, double moved)
    {
        if (!m_sizingFrom) m_sizingFrom = Nav().OpenPaneLength();
        auto most = (std::max)(LeastPane, (std::min)(MostPane, Root().ActualWidth() - LeastContent));
        Nav().OpenPaneLength(std::clamp(*m_sizingFrom + moved, LeastPane, most));
        PlacePaneSplitter();
    }

    void MainWindow::OnPaneSized(Agentur::Splitter const&, IInspectable const&)
    {
        m_sizingFrom.reset();
        if (!m_services) return;
        // At the text size 100 %, as ShowSize reads it.
        auto size = m_size > 0 ? m_size : 1.0;
        auto width = static_cast<int>(std::lround(Nav().OpenPaneLength() / size));
        // 300 is the width that grows with the text.
        if (width == static_cast<int>(DefaultPane)) ++width;
        m_services->Settings.NavPaneWidth = std::clamp(width, 200, 800);
        m_services->SaveSettings();
    }

    void MainWindow::OnPaneReset(Agentur::Splitter const&, IInspectable const&)
    {
        m_sizingFrom.reset();
        if (m_services)
        {
            m_services->Settings.NavPaneWidth = static_cast<int>(DefaultPane);
            m_services->SaveSettings();
        }
        auto size = m_size > 0 ? m_size : 1.0;
        Nav().OpenPaneLength(std::clamp(DefaultPane * size, DefaultPane, 480.0));
        PlacePaneSplitter();
    }

    // ------------------------------------------------------------- Changes

    void MainWindow::OnChangesSizing(Agentur::Splitter const&, double moved)
    {
        if (!m_services) return;
        if (!m_sizingFrom) m_sizingFrom = ChangesColumn().Width().Value;
        // Left is wider. PlaceChanges keeps it within what there is room for.
        m_services->Settings.ChangesWidth = (std::max)(1, static_cast<int>(std::lround(*m_sizingFrom - moved)));
        PlaceChats();
    }

    void MainWindow::OnChangesSized(Agentur::Splitter const&, IInspectable const&)
    {
        m_sizingFrom.reset();
        if (!m_services) return;
        if (auto width = ChangesColumn().Width().Value; width > 0) m_services->Settings.ChangesWidth = static_cast<int>(std::lround(width));
        m_services->SaveSettings();
    }

    void MainWindow::OnChangesReset(Agentur::Splitter const&, IInspectable const&)
    {
        m_sizingFrom.reset();
        if (!m_services) return;
        m_services->Settings.ChangesWidth = 0;
        m_services->SaveSettings();
        PlaceChats();
    }

    // ------------------------------------------------- between the chats

    void MainWindow::PlaceChatSplitters(Ui::Arrangement const& made)
    {
        auto make = [this](bool across)
        {
            Agentur::Splitter splitter;
            splitter.Across(across);
            Canvas::SetZIndex(splitter, 1);
            Automation::AutomationProperties::SetName(splitter, Strings::Get(across ? L"SplitterRows" : L"SplitterColumns"));
            splitter.Moving({ get_weak(), &MainWindow::SizeChats });
            splitter.Moved([weak = get_weak()](auto&&, auto&&)
            {
                if (auto self = weak.get())
                {
                    self->m_sharesFrom.clear();
                    self->m_sizingFrom.reset();
                }
            });
            splitter.Reset({ get_weak(), &MainWindow::ShareChatsEvenly });
            Chats().Children().Append(splitter);
            return splitter;
        };

        bool side = !made.Tabs;
        auto between = static_cast<size_t>(side ? made.Columns - 1 : 0);
        while (m_columnSplitters.size() < between) m_columnSplitters.push_back(make(false));
        // Not through a chat that has the whole lower half.
        int down = made.Rows;
        for (auto const& place : made.Places)
            if (place.Shown && place.Columns > 1 && place.Row == made.Rows - 1) down = made.Rows - 1;
        for (size_t i = 0; i < m_columnSplitters.size(); ++i)
        {
            auto const& splitter = m_columnSplitters[i];
            splitter.Visibility(i < between && down > 0 ? Visibility::Visible : Visibility::Collapsed);
            Grid::SetColumn(splitter, static_cast<int>(i) + 1);
            Grid::SetRow(splitter, 0);
            Grid::SetRowSpan(splitter, (std::max)(1, down));
            splitter.Margin(Thickness{ -4, 0, 0, 0 });
        }

        bool rows = side && made.Rows > 1;
        if (!m_rowSplitter && rows) m_rowSplitter = make(true);
        if (!m_rowSplitter) return;
        m_rowSplitter.Visibility(rows ? Visibility::Visible : Visibility::Collapsed);
        Grid::SetRow(m_rowSplitter, rows ? 1 : 0);
        Grid::SetColumn(m_rowSplitter, 0);
        Grid::SetColumnSpan(m_rowSplitter, (std::max)(1, made.Columns));
        m_rowSplitter.Margin(Thickness{ 0, -4, 0, 0 });
    }

    void MainWindow::SizeChats(Agentur::Splitter const& splitter, double moved)
    {
        bool across = splitter == m_rowSplitter;
        size_t at = 1;
        if (!across)
        {
            auto found = std::find(m_columnSplitters.begin(), m_columnSplitters.end(), splitter);
            if (found == m_columnSplitters.end()) return;
            at = static_cast<size_t>(found - m_columnSplitters.begin()) + 1;
        }
        auto& shares = across ? m_rowShares : m_columnShares;
        if (at >= shares.size()) return;
        // In DIPs from where the move began, so that the stars are widths.
        if (m_sharesFrom.size() != shares.size())
        {
            m_sharesFrom.clear();
            if (across)
                for (auto const& row : Chats().RowDefinitions()) m_sharesFrom.push_back(row.ActualHeight());
            else
                for (auto const& column : Chats().ColumnDefinitions()) m_sharesFrom.push_back(column.ActualWidth());
            if (m_sharesFrom.size() != shares.size()) return m_sharesFrom.clear();
        }
        auto before = m_sharesFrom[at - 1], after = m_sharesFrom[at];
        auto least = (std::min)(across ? LeastChatHigh : LeastChatWide, (before + after) / 2);
        auto first = std::clamp(before + moved, least, before + after - least);
        shares = m_sharesFrom;
        shares[at - 1] = first;
        shares[at] = before + after - first;
        PlaceChats();
    }

    void MainWindow::ShareChatsEvenly(Agentur::Splitter const& splitter, IInspectable const&)
    {
        m_sharesFrom.clear();
        auto& shares = splitter == m_rowSplitter ? m_rowShares : m_columnShares;
        std::fill(shares.begin(), shares.end(), 1.0);
        PlaceChats();
    }
}
