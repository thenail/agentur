#include "pch.h"
#include "MainWindow.xaml.h"
#include "Chat/Words.h"
#include "Link.h"
#include "Strings.h"

// What the window has to do with git (DESIGN.md section 11): the changes
// beside the chat, the numbers on the left side, and working copies.

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using ::Agentur::Repositories;
using ::Agentur::Core::Json::IsSet;
using ::Agentur::Core::Json::TextOf;
using ::Agentur::Core::Json::Value;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
namespace Ui = ::Agentur::Core::Ui;

namespace winrt::Agentur::implementation
{
    namespace
    {
        /// Beside a chat that is at least so wide; else over it.
        constexpr double LeastChat = 420, LeastChanges = 380, MostChanges = 760;
        /// A commit so soon after a turn may still be of that turn.
        constexpr ULONGLONG JustNow = 15'000;

        bool Same(std::wstring const& a, std::wstring const& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
    }

    void MainWindow::HearGit()
    {
        auto hear = [this](auto& event, auto handler) { m_forget.push_back([&event, token = event.Add(handler)] { event.Remove(token); }); };
        hear(m_services->Git->Changed, [this](std::wstring const&) { DrawSoon(); });
        hear(m_services->ChoreChanged, [this](std::wstring const& folder)
        {
            // Also when Changes is closed, or the button would stay.
            if (!IsSyncing(folder) && m_services->Settings.Trusts(folder)) m_services->Git->Look(folder, Repositories::Why::Now);
            DrawSoon();
        });
        hear(m_services->ConversationChanged, [this](std::wstring const& id, bool) { OnDid(id); });
        hear(m_services->WorktreeAnswered, [this](Value const& message) { if (m_copyAnswered) m_copyAnswered(message); });
        hear(m_services->Git->Committed, [this](std::wstring const& folder, std::vector<::Agentur::Core::Git::Commit> const& commits)
        {
            auto ids = Value::MakeArray(), list = Value::MakeArray();
            for (auto const& [id, did] : m_did)
                if ((did.Working || GetTickCount64() - did.At < JustNow) && Same(FolderOf(id), folder)) ids.Append(id);
            if (ids.Items().empty()) return;
            for (auto const& commit : commits)
            {
                auto each = Value::MakeObject();
                each.Set(L"id", commit.Id);
                each.Set(L"title", commit.Title);
                each.Set(L"files", commit.Files);
                list.Append(each);
            }
            Ask(Link::Type::Committed, { { L"ids", ids }, { L"commits", list } });
        });
    }

    std::wstring MainWindow::FolderOf(std::wstring const& id) const
    {
        auto status = Status(id);
        return status ? TextOf(*status, L"folder") : std::wstring();
    }

    void MainWindow::OnDid(std::wstring const& id)
    {
        auto status = Status(id);
        if (!status) return;
        auto state = TextOf(*status, L"state");
        auto what = state + L"\n" + TextOf(*status, L"doing");
        auto& did = m_did[id];
        if (did.What == what) return;
        bool first = did.What.empty(), was = did.Working;
        did.What = what;
        did.Working = state == L"working" || state == L"waiting";
        if (was || did.Working) did.At = GetTickCount64();
        if ((first && !did.Working) || (!was && !did.Working)) return;
        if (!did.Working) ReadTasksAsync();
        // Also of what is not on show: the number is on the left.
        if (auto folder = TextOf(*status, L"folder"); m_services->Settings.Trusts(folder))
            m_services->Git->Look(folder, was && !did.Working ? Repositories::Why::Now : Repositories::Why::Step);
    }

    void MainWindow::LookAtFolders(bool active)
    {
        if (!m_services) return;
        auto look = [&](std::wstring const& folder, Repositories::Why why) { if (!folder.empty() && m_services->Settings.Trusts(folder)) m_services->Git->Look(folder, why); };
        // The one the user looks at first.
        look(FolderOf(Panel()->Id()), active ? Repositories::Why::Step : Repositories::Why::Shown);
        for (auto const& row : m_rows)
            if (row.Is == Ui::Row::Kind::Project && !row.Gone) look(row.Tip, Repositories::Why::Shown);
    }

    // --------------------------------------------------- beside the chat

    void MainWindow::ToggleChanges(std::wstring const& project)
    {
        if (!m_services) return;
        auto of = project.empty() || Same(project, FolderOf(Panel()->Id())) ? std::wstring() : project;
        if (m_changes && ChangesPlace().Visibility() == Visibility::Visible && m_page == Shown::Chat && Same(of, m_changesOf)) return CloseChanges();
        if (of.empty() && FolderOf(Panel()->Id()).empty()) return;
        m_changesOf = of;
        ShowPage(Shown::Chat);
        if (!m_changes)
        {
            m_changes = make_self<ChangesPanel>();
            m_changes->Use(m_services);
            m_changes->Close = [this] { DispatcherQueue().TryEnqueue([this] { CloseChanges(); }); };
            m_changes->Cover = [this](bool on)
            {
                m_changesCover = on;
                PlaceChats();
            };
            m_changes->Key = [this](std::wstring const& key) { DoKey(key); };
            ChangesPlace().Child(*m_changes);
        }
        ChangesPlace().Visibility(Visibility::Visible);
        FollowChanges();
        PlaceChats();
        m_changes->FocusPage();
    }

    bool MainWindow::IsSyncing(std::wstring const& project) const
    {
        for (auto const& [folder, chore] : m_services->Chores)
            if (chore.Running && chore.What == L"sync" && Same(folder, project)) return true;
        return false;
    }

    void MainWindow::SyncProject(std::wstring const& project)
    {
        if (!m_services) return;
        bool open = m_changes && ChangesPlace().Visibility() == Visibility::Visible && m_page == Shown::Chat && Same(m_changes->Folder(), project);
        if (!open) ToggleChanges(project);
        if (m_changes && Same(m_changes->Folder(), project)) m_changes->DoChore(L"sync");
    }

    void MainWindow::CloseChanges()
    {
        if (!m_changes || ChangesPlace().Visibility() == Visibility::Collapsed) return;
        ChangesPlace().Visibility(Visibility::Collapsed);
        // Its page takes memory of its own, and is soon made again.
        ChangesPlace().Child(nullptr);
        m_changes->Leave();
        m_changes = nullptr;
        m_changesOf.clear();
        m_changesCover = false;
        PlaceChats();
        Panel()->FocusComposer();
    }

    void MainWindow::FollowChanges()
    {
        if (!m_changes) return;
        auto id = Panel()->Id();
        auto folder = FolderOf(id);
        if (!m_changesOf.empty()) return m_changes->Show(m_changesOf, {}, ::Agentur::Core::Chat::FileName(m_changesOf));
        if (folder.empty()) return;
        if (id == m_empty) id.clear();
        m_changes->Show(folder, id, {});
    }

    void MainWindow::PlaceChanges()
    {
        bool shown = ChangesPlace().Visibility() == Visibility::Visible;
        auto width = ChatsPage().ActualWidth();
        bool over = shown && (m_changesCover || width < LeastChat + LeastChanges);
        // As the user dragged it, leaving the chats what they need; otherwise a share of the room.
        int dragged = m_services ? m_services->Settings.ChangesWidth : 0;
        double wide = dragged > 0 ? std::clamp(static_cast<double>(dragged), LeastChanges, (std::max)(LeastChanges, width - LeastChat))
                                  : std::clamp(width * 0.42, LeastChanges, MostChanges);
        ChangesColumn().Width(GridLength{ shown && !over ? wide : 0.0, GridUnitType::Pixel });
        Grid::SetColumn(ChangesPlace(), over ? 0 : 1);
        ChangesPlace().BorderThickness(Thickness{ shown && !over ? 1.0 : 0.0, 0, 0, 0 });
        ChangesSplitter().Visibility(shown && !over ? Visibility::Visible : Visibility::Collapsed);
        Chats().Visibility(over ? Visibility::Collapsed : Visibility::Visible);
    }

    // ---------------------------------------------------- working copies

    fire_and_forget MainWindow::NewCopyAsync(std::wstring project, std::wstring given)
    {
        if (m_asking || !m_services || m_copyAnswered) co_return;
        m_asking = true;
        auto strong = get_strong();
        TextBox name;
        name.Header(box_value(Strings::Get(L"WorktreeName")));
        // What is written in the box already says what it is about.
        auto draft = m_services->Drafts.find(Panel()->Empty() ? std::wstring() : std::wstring(L"-"));
        name.Text(!given.empty() ? given : draft != m_services->Drafts.end() ? ::Agentur::Core::Git::NameFrom(draft->second.Text.substr(0, 60)) : std::wstring());
        name.PlaceholderText(L"fix-login");
        name.SelectAll();
        TextBlock about;
        about.Text(Strings::Format(L"WorktreeText", { ::Agentur::Core::Chat::FileName(project) }));
        about.TextWrapping(TextWrapping::Wrap);
        InfoBar problem;
        problem.Severity(InfoBarSeverity::Error);
        problem.IsClosable(false);
        ProgressBar at;
        at.IsIndeterminate(true);
        at.Visibility(Visibility::Collapsed);
        Automation::AutomationProperties::SetName(at, Strings::Get(L"WorktreeMaking"));
        StackPanel all;
        all.Spacing(16);
        all.Children().Append(about);
        all.Children().Append(name);
        all.Children().Append(at);
        all.Children().Append(problem);
        // A new branch, or one that is there: to go on with what an agent
        // did before, or with one from the server. Offered once they are read.
        namespace Git = ::Agentur::Core::Git;
        ComboBox from;
        from.Header(box_value(Strings::Get(L"WorktreeBranch")));
        from.HorizontalAlignment(HorizontalAlignment::Stretch);
        from.Items().Append(box_value(Strings::Get(L"WorktreeNewBranch")));
        from.SelectedIndex(0);
        from.Visibility(Visibility::Collapsed);
        all.Children().InsertAt(2, from);
        auto startable = std::make_shared<std::vector<Git::Branch>>();
        auto chosen = [from, startable]() -> Git::Branch const*
        {
            auto index = from.SelectedIndex();
            return index > 0 && index <= static_cast<int>(startable->size()) ? &(*startable)[index - 1] : nullptr;
        };
        if (m_services->Settings.Trusts(project))
            m_services->Git->Branches(project, [from, startable](std::vector<Git::Branch> const& branches)
            {
                if (!startable->empty()) return;
                *startable = Git::Startable(branches);
                for (auto const& each : *startable) from.Items().Append(box_value(::Agentur::Core::Chat::Visible(each.Name)));
                if (!startable->empty()) from.Visibility(Visibility::Visible);
            });
        // The name follows the branch, unless the user has written one.
        auto suggested = std::make_shared<std::wstring>(name.Text());
        auto filled = std::make_shared<std::wstring>(name.Text());
        from.SelectionChanged([=](auto&&, auto&&)
        {
            auto branch = chosen();
            auto called = ::Agentur::Core::Chat::FileName(project);
            about.Text(branch ? Strings::Format(L"WorktreeOnBranch", { called, ::Agentur::Core::Chat::Visible(branch->Name) }) : Strings::Format(L"WorktreeText", { called }));
            if (std::wstring(name.Text()) != *filled) return;
            auto local = branch ? Git::LocalName(*branch) : std::wstring();
            *filled = branch ? Git::NameFrom(local.substr(local.find_last_of(L'/') + 1)) : *suggested;
            name.Text(*filled);
        });
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Get(L"WorktreeTitle")));
        dialog.Content(all);
        dialog.PrimaryButtonText(Strings::Get(L"WorktreeYes"));
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        auto usable = [name, dialog] { dialog.IsPrimaryButtonEnabled(!Git::NameFrom(std::wstring(name.Text())).empty()); };
        name.TextChanged([usable](auto&&, auto&&) { usable(); });
        usable();
        auto begin = [this, name, from, chosen, dialog, at, problem, project]
        {
            name.IsEnabled(false);
            from.IsEnabled(false);
            dialog.IsPrimaryButtonEnabled(false);
            at.Visibility(Visibility::Visible);
            problem.IsOpen(false);
            m_wantsNew = true;
            auto branch = chosen();
            Ask(Link::Type::NewWorktree, { { L"folder", project }, { L"name", std::wstring(name.Text()) },
                                           { L"branch", branch ? branch->Name : std::wstring() }, { L"remote", branch && branch->Remote } });
        };
        // It stays until there is one, or until it says why there is not.
        dialog.PrimaryButtonClick([begin](auto&&, ContentDialogButtonClickEventArgs const& e)
        {
            e.Cancel(true);
            begin();
        });
        m_copyAnswered = [name, from, dialog, at, problem](Value const& message)
        {
            if (TextOf(message, L"what") != L"made") return;
            auto why = TextOf(message, L"problem");
            if (why.empty()) return dialog.Hide();
            at.Visibility(Visibility::Collapsed);
            problem.Message(Strings::Get(why == L"noCommit" ? L"WorktreeNoCommit" : L"WorktreeFailed"));
            problem.IsOpen(true);
            name.IsEnabled(true);
            from.IsEnabled(true);
            dialog.IsPrimaryButtonEnabled(true);
        };
        if (!given.empty()) begin();
        co_await dialog.ShowAsync();
        m_copyAnswered = nullptr;
        m_asking = false;
    }

    fire_and_forget MainWindow::RemoveCopyAsync(std::wstring id)
    {
        if (m_asking || !m_services || m_copyAnswered) co_return;
        m_asking = true;
        auto strong = get_strong();
        auto line = [](std::wstring const& text, wchar_t const* look = nullptr)
        {
            TextBlock block;
            block.Text(text);
            block.TextWrapping(TextWrapping::Wrap);
            if (look) block.Style(Application::Current().Resources().Lookup(box_value(look)).as<Microsoft::UI::Xaml::Style>());
            return block;
        };
        ProgressBar at;
        at.IsIndeterminate(true);
        Automation::AutomationProperties::SetName(at, Strings::Get(L"RemoveCopyTitle"));
        StackPanel told;
        told.Spacing(12);
        CheckBox branch;
        InfoBar problem;
        problem.Severity(InfoBarSeverity::Error);
        problem.IsClosable(false);
        StackPanel all;
        all.Spacing(16);
        all.Children().Append(told);
        all.Children().Append(at);
        all.Children().Append(problem);
        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.RequestedTheme(Root().ActualTheme());
        dialog.Title(box_value(Strings::Get(L"RemoveCopyTitle")));
        ScrollViewer room;
        room.Content(all);
        dialog.Content(room);
        dialog.PrimaryButtonText(Strings::Get(L"RemoveCopyYes"));
        dialog.IsPrimaryButtonEnabled(false);
        dialog.CloseButtonText(Strings::Get(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Close);
        auto seen = std::make_shared<std::wstring>();
        dialog.PrimaryButtonClick([this, dialog, at, problem, branch, seen, id](auto&&, ContentDialogButtonClickEventArgs const& e)
        {
            e.Cancel(true);
            dialog.IsPrimaryButtonEnabled(false);
            at.Visibility(Visibility::Visible);
            problem.IsOpen(false);
            Ask(Link::Type::RemoveWorktree, { { L"id", id }, { L"branch", branch.IsChecked() && branch.IsChecked().Value() }, { L"seen", *seen } });
        });
        m_copyAnswered = [this, dialog, at, problem, told, branch, line, seen, id](Value const& message)
        {
            auto what = TextOf(message, L"what"), why = TextOf(message, L"problem");
            if (TextOf(message, L"id") != id || what == L"made") return;
            if (what == L"removed" && why.empty()) return dialog.Hide();
            at.Visibility(Visibility::Collapsed);
            if (!why.empty())
            {
                problem.Message(Strings::Get(why == L"busy" ? L"RemoveCopyBusy" : why == L"open" ? L"RemoveCopyOpen" : why == L"changed" ? L"RemoveCopyChanged" : L"RemoveCopyFailed"));
                problem.IsOpen(true);
                // What there is now is told before it is asked for again.
                if (why == L"changed") Ask(Link::Type::CheckWorktree, { { L"id", id } });
                else dialog.IsPrimaryButtonEnabled(what == L"removed");
                return;
            }
            *seen = TextOf(message, L"seen");
            auto name = TextOf(message, L"branch");
            told.Children().Clear();
            told.Children().Append(line(Strings::Format(L"RemoveCopyText", { TextOf(message, L"folder") })));
            auto list = [&](std::wstring const& heading, wchar_t const* from, int count)
            {
                auto items = message.Find(from);
                if (!items || items->Items().empty()) return;
                StackPanel part;
                part.Children().Append(line(heading, L"StrongText"));
                for (auto const& each : items->Items()) part.Children().Append(line(each.AsString().value_or(L""), L"SecondaryCaption"));
                if (auto more = count - static_cast<int>(items->Items().size()); more > 0) part.Children().Append(line(Strings::Format(L"RemoveCopyMore", { std::to_wstring(more) }), L"SecondaryCaption"));
                told.Children().Append(part);
            };
            auto count = message.Find(L"fileCount");
            list(Strings::Get(L"RemoveCopyFiles"), L"files", count ? count->AsInt().value_or(0) : 0);
            list(Strings::Format(L"RemoveCopyCommits", { name }), L"commits", 0);
            branch.Content(box_value(Strings::Format(L"RemoveCopyBranch", { name })));
            told.Children().Append(branch);
            dialog.IsPrimaryButtonEnabled(true);
        };
        Ask(Link::Type::CheckWorktree, { { L"id", id } });
        co_await dialog.ShowAsync();
        m_copyAnswered = nullptr;
        m_asking = false;
    }
}
