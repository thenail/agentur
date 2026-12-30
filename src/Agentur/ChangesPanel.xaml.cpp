#include "pch.h"
#include "ChangesPanel.xaml.h"
#if __has_include("ChangesPanel.g.cpp")
#include "ChangesPanel.g.cpp"
#endif
#include <winrt/Microsoft.Web.WebView2.Core.h>
#include "Git/View.h"
#include "Link.h"
#include "Strings.h"
#include "Native/TextScale.h"
#include "Times.h"
#include "Trace.h"
#include "WebPage.h"
#include "Native/Editor.h"
#include "FileView.h"
#include "Render/Markdown.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Core = ::Agentur::Core;
namespace Link = ::Agentur::Link;
namespace Strings = ::Agentur::Strings;
using Core::Json::TextOf;
using ::Agentur::Repositories;

namespace winrt::Agentur::implementation
{
    namespace
    {
        constexpr wchar_t const* PageTexts[]{ L"PageShowAll", L"GitStaged", L"GitInCommit", L"Close" };

        Core::Chat::Say Say()
        {
            return [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); };
        }

        Core::Git::File const* FileIn(std::vector<Core::Git::File> const& files, std::wstring const& path)
        {
            auto there = std::find_if(files.begin(), files.end(), [&](auto const& each) { return each.Path == path; });
            return there == files.end() ? nullptr : &*there;
        }
    }

    void ChangesPanel::InitializeComponent()
    {
        ChangesPanelT::InitializeComponent();
        ActualThemeChanged([this](auto&&, auto&&) { ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark); });
        KeyDown([this](auto&&, Input::KeyRoutedEventArgs const& e)
        {
            if (e.Key() != Windows::System::VirtualKey::Escape || !Close) return;
            e.Handled(true);
            Close();
        });
        auto name = [](FrameworkElement const& element, wchar_t const* key)
        {
            ToolTipService::SetToolTip(element, box_value(Strings::Get(key)));
            Automation::AutomationProperties::SetName(element, Strings::Get(key));
        };
        name(CloseButton(), L"CloseChanges");
        name(RefreshButton(), L"Refresh");
        auto queue = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        m_soon = queue.CreateTimer();
        m_soon.Interval(std::chrono::seconds(1));
        m_soon.IsRepeating(false);
        m_soon.Tick([this](auto&&, auto&&) { m_editsKnown = m_sinceKnown = false; Fetch(); });
        // For what is changed by something else than an agent.
        m_rounds = queue.CreateTimer();
        m_rounds.Interval(std::chrono::seconds(10));
        m_rounds.Tick([this](auto&&, auto&&)
        {
            if (!m_services->Settings.Trusts(m_folder)) return;
            m_services->Git->Look(m_folder, Repositories::Why::Step);
            // An agent in a worktree commits on its branch without anything
            // here changing.
            m_branchesKnown = false;
            Fetch();
        });
        // White until it has been drawn, otherwise.
        ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark);
        StartPage();
    }

    fire_and_forget ChangesPanel::StartPage()
    {
        auto strong = get_strong();
        using namespace Microsoft::Web::WebView2::Core;
        if (!co_await ::Agentur::WebPage::StartAsync(Page(), [this] { return m_services && m_heard.empty(); })) co_return;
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
            ::Agentur::Trace::Log(L"changes: the page failed (" + std::to_wstring(static_cast<int>(args.ProcessFailedKind())) + L")");
            if (args.ProcessFailedKind() != CoreWebView2ProcessFailedKind::RenderProcessExited) return;
            if (auto self = weak.get()) self->m_pageReady = false;
            sender.Reload();
        });
        ::Agentur::WebPage::Paint(Page(), ActualTheme() == ElementTheme::Dark);
        core.Navigate(std::wstring(::Agentur::WebPage::Origin) + L"git.html");
    }

    void ChangesPanel::Use(::Agentur::Services* services)
    {
        m_services = services;
        m_heard = { m_services->Git->Changed.Add([this](std::wstring const& folder)
                    {
                        if (folder != m_folder) return;
                        m_sinceKnown = false;
                        Fetch();
                        Draw();
                    }),
                    m_services->EditsArrived.Add([this](Value const& message) { OnEdits(message); }),
                    m_services->ConversationChanged.Add([this](std::wstring const& id, bool)
                    {
                        auto status = id == m_conversation ? Status() : nullptr;
                        if (!status) return;
                        auto did = TextOf(*status, L"state") + L"\n" + TextOf(*status, L"doing");
                        if (std::exchange(m_did, did) != did) m_soon.Start();
                    }),
                    m_services->ChoreChanged.Add([this](std::wstring const& folder)
                    {
                        if (folder != m_folder) return;
                        // What it did is seen at once, and not ten seconds later.
                        if (m_services->Settings.Trusts(m_folder)) m_services->Git->Look(m_folder, Repositories::Why::Now);
                        Draw();
                    }) };
    }

    void ChangesPanel::Leave()
    {
        m_soon.Stop();
        m_rounds.Stop();
        m_services->Git->Changed.Remove(m_heard[0]);
        m_services->EditsArrived.Remove(m_heard[1]);
        m_services->ConversationChanged.Remove(m_heard[2]);
        m_services->ChoreChanged.Remove(m_heard[3]);
        m_heard.clear();
        m_services->Git->SetDetailed({});
        m_pageReady = false;
        Page().Close();
        Close = nullptr;
        Cover = nullptr;
        Key = nullptr;
    }

    Core::Json::Value const* ChangesPanel::Status() const
    {
        for (auto const& conversation : m_services->Conversations)
            if (!m_conversation.empty() && TextOf(conversation, L"id") == m_conversation) return &conversation;
        return nullptr;
    }

    std::wstring ChangesPanel::Base() const
    {
        auto status = Status();
        return status && InGit() ? TextOf(*status, L"base") : std::wstring();
    }

    bool ChangesPanel::InGit() const
    {
        auto repository = m_services->Git->Of(m_folder);
        return repository && repository->Git;
    }

    void ChangesPanel::Show(std::wstring const& folder, std::wstring const& conversation, std::wstring const& project)
    {
        bool same = folder == m_folder && conversation == m_conversation;
        m_project = project;
        if (!same)
        {
            if (folder != m_folder)
            {
                m_commits.clear();
                m_inCommit.clear();
                m_commitsKnown = false;
                m_commitsCame.clear();
                m_branches.clear();
                m_branchesKnown = false;
                m_branch.clear();
            }
            m_folder = folder;
            m_conversation = conversation;
            m_since.clear();
            m_edits.clear();
            m_sinceKnown = m_editsKnown = false;
        }
        if (m_services->Settings.Trusts(m_folder))
        {
            m_services->Git->SetDetailed(m_folder);
            m_services->Git->Look(m_folder, Repositories::Why::Now);
        }
        m_rounds.Start();
        Fetch();
        Draw();
    }

    void ChangesPanel::OnRefresh(IInspectable const&, RoutedEventArgs const&) { m_services->Git->Look(m_folder, Repositories::Why::Asked); }

    void ChangesPanel::Fetch()
    {
        auto repository = m_services->Git->Of(m_folder);
        auto key = ViewKey();
        auto weak = get_weak();
        // Only without git: with it, what the conversation did is among the rest.
        bool conversation = repository && !repository->Git;
        if (conversation && !m_conversation.empty())
        {
            if (auto base = Base(); !base.empty())
            {
                if (std::exchange(m_sinceKnown, true)) return;
                m_services->Git->Since(m_folder, base, [weak, key](std::vector<File> const& files)
                {
                    auto self = weak.get();
                    if (!self || self->m_heard.empty() || self->ViewKey() != key) return;
                    self->m_since = files;
                    self->Draw();
                });
            }
            else if (!std::exchange(m_editsKnown, true))
            {
                auto message = Link::Make(Link::Type::Edits);
                message.Set(L"id", m_conversation);
                m_services->Send(message);
            }
        }
        else if (repository && repository->Git)
        {
            if (!std::exchange(m_branchesKnown, true))
                m_services->Git->Branches(m_folder, [weak, folder = m_folder](std::vector<Core::Git::Branch> const& branches)
                {
                    auto self = weak.get();
                    if (!self || self->m_heard.empty() || self->m_folder != folder) return;
                    self->TakeBranches(branches);
                });
            auto now = CommitsKey();
            if (m_commitsKnown && m_commitsOf == now) return;
            m_commitsKnown = true;
            m_commitsOf = now;
            m_services->Git->Commits(m_folder, [weak, folder = m_folder, now](std::vector<Core::Git::Commit> const& commits)
            {
                auto self = weak.get();
                // Not of a branch that is no longer the one chosen.
                if (!self || self->m_heard.empty() || self->m_folder != folder || self->m_commitsOf != now) return;
                self->m_commits = commits;
                self->m_commitsCame = now;
                self->Draw();
            }, m_branch);
        }
    }

    std::wstring ChangesPanel::CommitsKey() const
    {
        auto repository = m_services->Git->Of(m_folder);
        if (!repository) return {};
        auto key = repository->Now.Commit + L"\n" + std::to_wstring(repository->Now.Ahead) + L"\n" + m_branch;
        // Another branch's commits change with it.
        for (auto const& each : m_branches)
            if (!each.Remote && each.Name == m_branch) key += L"\n" + each.Commit;
        return key;
    }

    void ChangesPanel::TakeBranches(std::vector<Core::Git::Branch> const& branches)
    {
        bool same = branches == m_branches;
        m_branches = branches;
        auto repository = m_services->Git->Of(m_folder);
        auto current = repository ? repository->Now.Branch : std::wstring();
        // One that is gone, or checked out here now, is the one checked out.
        if (!m_branch.empty() && (m_branch == current || std::none_of(m_branches.begin(), m_branches.end(), [&](auto const& each) { return !each.Remote && each.Name == m_branch; })))
        {
            m_branch.clear();
            same = false;
        }
        if (same) return;
        Fetch();
        Draw();
    }

    void ChangesPanel::OnEdits(Value const& message)
    {
        if (TextOf(message, L"id") != m_conversation) return;
        if (auto blocks = message.Find(L"blocks"))
        {
            auto out = Value::MakeObject();
            out.Set(L"type", L"file");
            out.Set(L"key", ViewKey());
            out.Set(L"id", TextOf(message, L"path"));
            out.Set(L"commit", L"");
            out.Set(L"blocks", *blocks);
            if (TextOf(message, L"path") == m_wholeOf)
            {
                m_wholeOf.clear();
                out.Set(L"whole", true);
            }
            Post(out);
            return;
        }
        m_edits.clear();
        if (auto files = message.Find(L"files"))
            for (auto const& each : files->Items())
            {
                auto number = [&](wchar_t const* name) { auto value = each.Find(name); return value ? value->AsInt().value_or(0) : 0; };
                m_edits.push_back({ TextOf(each, L"path"), Core::Json::IsSet(each, L"new"), number(L"added"), number(L"removed") });
            }
        Draw();
    }

    void ChangesPanel::Draw()
    {
        if (!m_services || m_folder.empty()) return;
        auto say = Say();
        auto repository = m_services->Git->Of(m_folder);
        bool git = repository && repository->Git;
        bool trusted = m_services->Settings.Trusts(m_folder);
        bool known = repository || !trusted;

        TitleText().Text(m_project.empty() ? Strings::Get(L"Changes") : Strings::Format(L"ChangesIn", { m_project }));
        std::wstring branch, tip;
        if (git)
        {
            branch = repository->Now.Branch.empty() ? Strings::Get(L"GitDetached") : Core::Chat::Visible(repository->Now.Branch);
            if (auto sync = Core::Git::SyncText(repository->Now, say); !sync.empty())
            {
                branch += L" \x00B7 " + sync;
                tip = Strings::Get(L"GitAsOfFetch");
            }
        }
        BranchText().Text(branch);
        BranchText().Visibility(branch.empty() ? Visibility::Collapsed : Visibility::Visible);
        ToolTipService::SetToolTip(BranchText(), tip.empty() ? nullptr : box_value(tip));
        RefreshButton().Visibility(git && repository->Slow() ? Visibility::Visible : Visibility::Collapsed);

        // With git, what is not committed beside the commits; without, only
        // what the agent has told.
        auto view = Value::MakeObject();
        if (git)
        {
            ForgetOldChore(*repository);
            auto const& now = repository->Now;
            view = Core::Git::FileRows(now.Files, now.Total, repository->Within, say);
            view.Set(L"counting", !repository->Counted);
            if (now.Files.empty()) view.Set(L"nothing", Strings::Get(L"NothingChanged"));
            view.Set(L"chore", ChoreView(!now.Files.empty(), Core::Git::SyncText(now, say), now.Ahead, now.Behind));
            view.Set(L"pick", true);
            auto commits = Value::MakeObject();
            commits.Set(L"commits", Core::Git::CommitRows(m_commits, Core::Time::Now(), say, Strings::Language()));
            if (repository->Now.Commit.empty()) commits.Set(L"nothing", Strings::Get(L"NoCommits"));
            else if (!m_branch.empty() && m_commits.empty() && m_commitsCame == m_commitsOf) commits.Set(L"nothing", Strings::Format(L"BranchAllHere", { Core::Chat::Visible(m_branch) }));
            if (auto choices = Core::Git::BranchChoices(m_branches, now.Branch, say); !choices.Items().empty())
            {
                auto branches = Value::MakeObject();
                branches.Set(L"label", Strings::Get(L"BranchPick"));
                branches.Set(L"chosen", m_branch);
                branches.Set(L"choices", choices);
                commits.Set(L"branches", branches);
            }
            view.Set(L"history", commits);
            auto headings = Value::MakeObject();
            headings.Set(L"now", Strings::Get(L"GitTab_now"));
            headings.Set(L"commits", Strings::Get(L"GitTab_commits"));
            view.Set(L"headings", headings);
        }
        else if (known && !m_conversation.empty())
        {
            bool copy = !Base().empty();
            view = copy ? Core::Git::FileRows(m_since, 0, repository->Within, say) : Core::Git::EditRows(m_edits, m_folder, say);
            if (copy ? m_since.empty() : m_edits.empty()) view.Set(L"nothing", Strings::Get(copy ? L"NothingChangedHere" : L"NothingReported"));
            else if (!copy) view.Set(L"note", Strings::Get(L"OnlyReported"));
        }
        else if (known) view.Set(L"nothing", Strings::Get(L"NoGit"));
        view.Set(L"type", L"view");
        view.Set(L"key", ViewKey());
        Post(view);
    }

    void ChangesPanel::ForgetOldChore(::Agentur::Repositories::Repository const& repository)
    {
        auto found = m_services->Chores.find(m_folder);
        if (found == m_services->Chores.end())
        {
            m_choreLeft.reset();
            return;
        }
        auto const& chore = found->second;
        // One that failed or did not begin waits for the user to close it.
        if (chore.Running || chore.Failed || !chore.Problem.empty() || !chore.Ended) return;
        // Only what was read wholly after it: a read that began before may
        // still have the files it committed.
        // Nor halfway, before the lines are counted.
        if (repository.Reading || !repository.ReadAt || repository.ReadAt - repository.Took <= chore.Ended) return;
        if (!m_choreLeft || m_choreLeft->first != chore.Ended)
        {
            m_choreLeft = std::pair{ chore.Ended, repository.Now.Files };
            return;
        }
        if (m_choreLeft->second == repository.Now.Files) return;
        m_choreLeft.reset();
        m_services->Chores.erase(found);
    }

    Core::Json::Value ChangesPanel::ChoreView(bool changed, std::wstring const& sync, int ahead, int behind) const
    {
        auto found = m_services->Chores.find(m_folder);
        auto const* chore = found == m_services->Chores.end() ? nullptr : &found->second;
        bool running = chore && chore->Running;
        auto view = Value::MakeObject();
        auto buttons = Value::MakeArray();
        for (auto [id, text, tip, on] : { std::tuple{ L"commit", L"ChoreCommit", L"ChoreCommitTip", changed }, std::tuple{ L"sync", L"ChoreSync", L"ChoreSyncTip", true } })
        {
            auto button = Value::MakeObject();
            button.Set(L"id", id);
            button.Set(L"text", Strings::Get(text));
            auto told = Strings::Get(tip);
            if (std::wstring_view(id) == L"sync" && !sync.empty())
            {
                told += L"\n" + sync;
                // Short on the button; Narrator says the words.
                button.Set(L"ahead", ahead);
                button.Set(L"behind", behind);
                button.Set(L"said", Strings::Get(text) + L", " + sync);
            }
            button.Set(L"tip", told);
            button.Set(L"off", running || !on);
            buttons.Append(button);
        }
        view.Set(L"buttons", buttons);
        if (!chore) return view;
        auto log = Value::MakeArray();
        for (auto const& each : chore->Said.Items())
        {
            auto line = Value::MakeObject();
            if (auto text = TextOf(each, L"text"); !text.empty()) line.Set(L"html", Core::Render::MarkdownToHtml(text));
            else
            {
                line.Set(L"step", TextOf(each, L"step"));
                line.Set(L"command", TextOf(each, L"command"));
            }
            log.Append(line);
        }
        auto problem = chore->Problem == L"noAgent" ? Strings::Get(L"ChoreNoAgent")
                     : !running && chore->Failed && log.Items().empty() ? Strings::Get(L"ChoreStopped") : std::wstring();
        if (!problem.empty())
        {
            auto line = Value::MakeObject();
            line.Set(L"problem", problem);
            log.Append(line);
        }
        view.Set(L"log", log);
        if (running) view.Set(L"working", Strings::Get(chore->What == L"sync" ? L"ChoreSyncing" : L"ChoreCommitting"));
        else view.Set(L"failed", chore->Failed);
        return view;
    }

    void ChangesPanel::ShowSize()
    {
        if (m_pageReady) Post(::Agentur::Native::TextScale::Message(XamlRoot()));
    }

    void ChangesPanel::Post(Value const& message)
    {
        if (m_pageReady) Page().CoreWebView2().PostWebMessageAsJson(Core::Json::WriteCompact(message));
    }

    void ChangesPanel::SetCover(bool on)
    {
        if (std::exchange(m_covers, on) == on) return;
        Heading().Visibility(on ? Visibility::Collapsed : Visibility::Visible);
        if (Cover) Cover(on);
    }

    void ChangesPanel::CloseFile()
    {
        if (!m_covers) return;
        auto message = Value::MakeObject();
        message.Set(L"type", L"shut");
        Post(message);
        SetCover(false);
    }

    void ChangesPanel::OpenFile(std::wstring const& key, std::wstring const& commit, bool whole)
    {
        auto then = [weak = get_weak(), view = ViewKey(), key, commit, whole](Value const& blocks)
        {
            auto self = weak.get();
            if (!self || self->m_heard.empty()) return;
            auto message = Value::MakeObject();
            message.Set(L"type", L"file");
            message.Set(L"key", view);
            message.Set(L"id", key);
            message.Set(L"commit", commit);
            message.Set(L"blocks", blocks);
            message.Set(L"whole", whole);
            self->Post(message);
        };
        if (!commit.empty())
        {
            if (auto file = FileIn(m_inCommit[commit], key)) m_services->Git->DiffIn(m_folder, commit, *file, then, whole);
        }
        else if (InGit())
        {
            if (auto file = FileIn(m_services->Git->Of(m_folder)->Now.Files, key)) m_services->Git->Diff(m_folder, *file, then, whole);
        }
        else if (auto base = Base(); !base.empty())
        {
            if (auto file = FileIn(m_since, key)) m_services->Git->DiffSince(m_folder, base, *file, then, whole);
        }
        else
        {
            auto message = Link::Make(Link::Type::Edits);
            message.Set(L"id", m_conversation);
            message.Set(L"path", key);
            if (whole) m_wholeOf = key;
            m_services->Send(message);
        }
    }

    void ChangesPanel::OnPageMessage(std::wstring const& json)
    {
        auto message = Core::Json::Parse(json);
        if (!message || m_heard.empty()) return;
        auto type = TextOf(*message, L"type"), id = TextOf(*message, L"id");
        if (type == L"ready")
        {
            m_pageReady = true;
            // After a failure it begins again, with nothing open.
            SetCover(false);
            auto texts = Value::MakeObject();
            for (auto key : PageTexts) texts.Set(key, Strings::Get(key));
            for (auto key : ::Agentur::FileView::Texts) texts.Set(key, Strings::Get(key));
            auto hello = Value::MakeObject();
            hello.Set(L"type", L"texts");
            hello.Set(L"texts", texts);
            hello.Set(L"lang", Strings::Language());
            ::Agentur::Native::TextScale::Tell(hello, XamlRoot());
            Post(hello);
            Draw();
        }
        else if (type == L"open") OpenFile(id, TextOf(*message, L"commit"));
        else if (type == L"whole")
        {
            SetCover(true);
            OpenFile(id, TextOf(*message, L"commit"), true);
        }
        else if (type == L"shut") SetCover(false);
        else if (type == L"chore")
        {
            auto chore = m_services->Chores.find(m_folder);
            bool running = chore != m_services->Chores.end() && chore->second.Running;
            if (running || !InGit() || !m_services->Settings.Trusts(m_folder)) return;
            auto ask = Link::Make(Link::Type::DoChore);
            ask.Set(L"folder", m_folder);
            ask.Set(L"what", id);
            ask.Set(L"language", Strings::Language());
            if (id == L"commit")
            {
                // The files the user unticked, of those that have changed.
                auto const& files = m_services->Git->Of(m_folder)->Now.Files;
                auto leave = Value::MakeArray();
                size_t left = 0;
                if (auto list = message->Find(L"leave"))
                    for (auto const& each : list->Items())
                        if (auto path = each.AsString(); path && FileIn(files, *path))
                        {
                            leave.Append(*path);
                            ++left;
                        }
                if (!files.empty() && left >= files.size()) return;
                if (left) ask.Set(L"leave", leave);
            }
            m_services->Send(ask);
        }
        else if (type == L"unchore")
        {
            if (auto found = m_services->Chores.find(m_folder); found != m_services->Chores.end() && !found->second.Running) m_services->Chores.erase(found);
            Draw();
        }
        else if (type == L"branch")
        {
            // Only one that is here, and not the one checked out, which is "".
            auto repository = m_services->Git->Of(m_folder);
            bool here = std::any_of(m_branches.begin(), m_branches.end(), [&](auto const& each) { return !each.Remote && each.Name == id; });
            if (!id.empty() && (!here || !repository || id == repository->Now.Branch)) id.clear();
            if (id == m_branch) return;
            m_branch = id;
            m_commits.clear();
            Fetch();
            Draw();
        }
        else if (type == L"commit")
        {
            // Only one that is on the list.
            if (std::none_of(m_commits.begin(), m_commits.end(), [&](auto const& each) { return each.Id == id; })) return;
            m_services->Git->FilesIn(m_folder, id, [weak = get_weak(), key = ViewKey(), id](std::vector<File> const& files)
            {
                auto self = weak.get();
                if (!self || self->m_heard.empty() || self->ViewKey() != key) return;
                self->m_inCommit[id] = files;
                auto out = Core::Git::FileRows(files, 0, {}, Say());
                out.Set(L"type", L"commit");
                out.Set(L"key", key);
                out.Set(L"id", id);
                self->Post(out);
            });
        }
        else if (type == L"file")
        {
            auto path = TextOf(*message, L"path");
            auto repository = m_services->Git->Of(m_folder);
            if (repository && repository->Git && path.find(L':') == std::wstring::npos) path = repository->Top + L"/" + path;
            std::replace(path.begin(), path.end(), L'/', L'\\');
            ::Agentur::FileView::Open(*m_services->Git, path, m_folder, [weak = get_weak()](Value const& told)
            {
                if (auto self = weak.get(); self && !self->m_heard.empty()) self->Post(told);
            });
        }
        else if (type == L"edit") ::Agentur::FileView::Edit(TextOf(*message, L"path"));
        else if (type == L"close")
        {
            if (Close) Close();
        }
        else if (type == L"key" && Key) Key(TextOf(*message, L"key"));
    }
}
