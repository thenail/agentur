#include "pch.h"
#include "Conversations.h"
#include <algorithm>
#include "Agents/Claude/Control.h"
#include "Chat/HandOver.h"
#include "Git/Chores.h"
#include "Git/View.h"
#include "Link.h"
#include "Strings.h"
#include "Trace.h"
#include "Worktrees.h"
#include "Native/Git.h"

// What the host has to do with git (DESIGN.md section 11): working copies of
// their own for conversations, what a conversation says it has changed, and
// the Changes view's Commit and Sync, which an agent does without a
// conversation.
// What has changed in a project is read in the window's process.

namespace Agentur
{
    namespace Agents = Core::Agents;
    using Agents::Claude::Transcript::Page;
    namespace Transcript = Agents::Claude::Transcript;
    using Core::Json::IsSet;
    using Core::Json::TextOf;
    using Core::Json::Value;

    Conversations::Copy const* Conversations::CopyOf(std::wstring const& folder) const
    {
        for (auto const& each : m_copies)
            if (Worktrees::Holds(each, folder)) return &each;
        return nullptr;
    }

    std::wstring Conversations::WholeOf(std::wstring const& folder) const
    {
        auto copy = CopyOf(folder);
        return copy ? copy->Project : Transcript::ProjectOf(folder);
    }

    void Conversations::OnCopies(std::function<void()> work)
    {
        // Of its own: making one can take minutes in a large project.
        if (!m_copier) m_copier = std::make_unique<Worker>();
        m_copier->Post(std::move(work));
    }

    void Conversations::Back(std::function<void()> work)
    {
        m_dispatcher.TryEnqueue([alive = std::weak_ptr(m_alive), work = std::move(work)] { if (alive.lock()) work(); });
    }

    void Conversations::TellCopy(wchar_t const* what, std::wstring const& id, std::wstring const& problem, std::function<void(Value&)> const& more)
    {
        auto message = Link::Make(Link::Type::Worktree);
        message.Set(L"what", what);
        message.Set(L"id", id);
        message.Set(L"problem", problem);
        if (more) more(message);
        m_send(message);
    }

    void Conversations::MakeCopy(std::wstring const& project, std::wstring const& name, std::wstring const& branch, bool remote)
    {
        // Checked here, where agents are started, whoever asks.
        if (!m_settings.Trusts(project)) return TellCopy(L"made", {}, L"failed");
        OnCopies([this, project, name, branch, remote]
        {
            auto made = Worktrees::Make(project, name, branch, remote);
            Back([this, made]
            {
                if (!made.Problem.empty()) return TellCopy(L"made", {}, made.Problem);
                Safely([&] { m_store->Put(made.Copy); });
                m_copies.push_back(made.Copy);
                // The user trusts what it is a copy of.
                if (Trust) Trust(Worktrees::Root());
                TellCopy(L"made", {}, {});
                New(made.Folder, Preferred(m_settings.LastAgent));
            });
        });
    }

    void Conversations::LookAtCopy(Conversation const& conversation)
    {
        auto copy = CopyOf(conversation.Is.Folder);
        auto id = conversation.Is.Id;
        if (!copy) return TellCopy(L"checked", id, L"failed");
        OnCopies([this, id, copy = *copy]
        {
            auto state = Worktrees::Look(copy);
            Back([this, id, state, copy]
            {
                TellCopy(L"checked", id, state.Ok ? L"" : L"failed", [&](Value& message)
                {
                    auto list = [](std::vector<std::wstring> const& from)
                    {
                        auto all = Value::MakeArray();
                        for (auto const& each : from) all.Append(Core::Chat::Visible(each));
                        return all;
                    };
                    message.Set(L"folder", copy.Folder);
                    message.Set(L"branch", copy.Branch);
                    message.Set(L"files", list(state.Files));
                    message.Set(L"fileCount", state.FileCount);
                    message.Set(L"commits", list(state.Commits));
                    message.Set(L"seen", state.Seen);
                });
            });
        });
    }

    void Conversations::RemoveCopy(Conversation const& asked, bool branch, std::wstring const& seen)
    {
        auto copy = CopyOf(asked.Is.Folder);
        auto id = asked.Is.Id;
        if (!copy) return TellCopy(L"removed", id, L"failed");
        for (auto& each : m_all)
            if (Worktrees::Holds(*copy, each->Is.Folder) && (each->Busy() || (each->Elsewhere && !each->Process))) return TellCopy(L"removed", id, L"busy");
        for (auto& each : m_all)
            if (Worktrees::Holds(*copy, each->Is.Folder)) EndProcess(*each);
        OnCopies([this, id, copy = *copy, branch, seen]
        {
            auto problem = Worktrees::Remove(copy, branch, seen);
            Back([this, id, copy, problem]
            {
                if (problem.empty())
                {
                    // It stays in the store without a branch, so that what
                    // was said in it stays with its project.
                    for (auto& each : m_copies)
                        if (each.Folder == copy.Folder)
                        {
                            each.Branch.clear();
                            Safely([&] { m_store->Put(each); });
                        }
                    for (auto& each : m_all)
                        if (Worktrees::Holds(copy, each->Is.Folder))
                        {
                            m_gone.insert(each->Is.Folder);
                            Tell(*each);
                        }
                }
                TellCopy(L"removed", id, problem);
            });
        });
    }

    void Conversations::ForsakeCopies()
    {
        for (auto const& copy : m_copies)
        {
            if (copy.Branch.empty() || std::any_of(m_all.begin(), m_all.end(), [&](auto const& each) { return Worktrees::Holds(copy, each->Is.Folder); })) continue;
            OnCopies([this, copy]
            {
                if (!Worktrees::Forsake(copy)) return;
                Back([this, folder = copy.Folder]
                {
                    std::erase_if(m_copies, [&](auto const& each) { return each.Folder == folder; });
                    Safely([&] { m_store->RemoveWorktree(folder); });
                });
            });
        }
    }

    // ---------------------------------------------------- what was changed

    void Conversations::ReadThrough(Conversation& conversation, std::function<void(Items const&)> take, std::function<void()> done)
    {
        KeepItems(conversation, true);
        auto const& is = conversation.Is;
        auto stored = is.Ran || !conversation.Who().HasFiles;
        auto file = conversation.HistoryFile();
        auto to = is.Ran ? is.HistoryTo : Transcript::SizeOf(is.File);
        if (!conversation.Who().HasFiles) file.clear();
        m_reader->Post([alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher, id = is.Id, take = std::move(take), done = std::move(done), stored, file, to]
        {
            if (!file.empty() && to > 0)
            {
                Reading session([](std::string const&) { return false; });
                Transcript::Read(file, 0, to, session);
                take(session.Items());
            }
            if (stored)
                try
                {
                    // One that is this thread's own.
                    Core::Store::Store store(Core::Store::Store::DefaultPath());
                    constexpr int Some = 200;
                    for (long long after = 0;;)
                    {
                        auto page = store.ItemsAfter(id, after, Some);
                        take(page.Items);
                        if (!page.After || page.To <= after) break;
                        after = page.To;
                    }
                }
                catch (Core::Store::StoreError const& e)
                {
                    Trace::Log(L"store: " + e.Message);
                }
            dispatcher.TryEnqueue([alive, done] { if (alive.lock()) done(); });
        });
    }

    void Conversations::TellEdits(Conversation& conversation, std::wstring const& path)
    {
        struct Found
        {
            std::vector<Core::Git::Edited> Edits;
            Value Blocks = Value::MakeArray();
        };
        auto found = std::make_shared<Found>();
        ReadThrough(conversation, [found, path](Items const& items)
        {
            if (path.empty()) Core::Git::TakeEdits(found->Edits, items);
            else Core::Git::TakeEditBlocks(found->Blocks, items, path);
        }, [this, found, path, id = conversation.Is.Id]
        {
            auto message = Link::Make(Link::Type::Edits);
            message.Set(L"id", id);
            if (!path.empty())
            {
                message.Set(L"path", path);
                message.Set(L"blocks", found->Blocks);
            }
            else
            {
                auto files = Value::MakeArray();
                for (auto const& each : found->Edits)
                {
                    auto one = Value::MakeObject();
                    one.Set(L"path", each.Path);
                    one.Set(L"new", each.New);
                    one.Set(L"added", each.Added);
                    one.Set(L"removed", each.Removed);
                    files.Append(one);
                }
                message.Set(L"files", files);
            }
            m_send(message);
        });
    }

    void Conversations::DoChore(std::wstring const& folder, std::wstring const& what, std::wstring const& language, std::vector<std::wstring> const& leave)
    {
        if (!Core::Git::IsChore(what) || folder.empty() || !m_settings.Trusts(folder)) return;
        auto tell = [this, folder, what](std::function<void(Value&)> const& more)
        {
            auto message = Link::Make(Link::Type::Chore);
            message.Set(L"folder", folder);
            message.Set(L"what", what);
            more(message);
            m_send(message);
        };
        auto refuse = [&](wchar_t const* problem)
        {
            tell([problem](Value& message) { message.Set(L"over", true); message.Set(L"failed", true); message.Set(L"problem", problem); });
        };
        // Claude Code alone can be told to refuse all else without asking.
        constexpr wchar_t agent[] = L"claude";
        if (auto tool = m_tools.find(agent); tool == m_tools.end() || tool->second.Path.empty()) return refuse(L"noAgent");
        if (!m_chores.insert(folder).second) return refuse(L"busy");
        Trace::Log(L"chore: " + what + L" in " + folder);
        tell([](Value& message) { message.Set(L"begun", true); });

        namespace Control = Agents::Claude::Control;
        struct Heard
        {
            bool Over{ false };
        };
        auto heard = std::make_shared<Heard>();
        auto alive = std::weak_ptr(m_alive);
        auto dispatcher = m_dispatcher;
        auto pass = [alive, dispatcher, tell](std::vector<Control::ChorePart> parts)
        {
            dispatcher.TryEnqueue([alive, tell, parts = std::move(parts)]
            {
                if (!alive.lock()) return;
                for (auto const& part : parts)
                    tell([&](Value& message)
                    {
                        if (part.Over)
                        {
                            message.Set(L"over", true);
                            message.Set(L"failed", part.Failed);
                        }
                        if (part.Text.empty() && part.Step.empty() && part.Command.empty()) return;
                        auto said = Value::MakeObject();
                        if (!part.Text.empty()) said.Set(L"text", part.Text);
                        if (!part.Step.empty()) said.Set(L"step", part.Step);
                        if (!part.Command.empty()) said.Set(L"command", part.Command);
                        message.Set(L"part", said);
                    });
            });
        };
        Agents::Message prompt;
        prompt.Text = Core::Git::ChorePrompt(what, language, leave);
        // Pushing can take a while; nothing it may do takes longer.
        // As chosen in Settings; Sonnet at low effort when nothing is.
        auto model = m_settings.Chore();
        AskIn(agent, Control::ChoreArguments(Core::Git::ChoreAbout(), model.Model, model.Effort), folder, { Control::UserMessage(prompt) }, 600,
            [heard, pass](std::string& text, std::string&)
            {
                std::vector<Control::ChorePart> parts;
                for (size_t end; (end = text.find('\n')) != std::string::npos;)
                {
                    for (auto& part : Control::ReadChore(std::string_view(text).substr(0, end))) parts.push_back(std::move(part));
                    text.erase(0, end + 1);
                }
                bool over = std::any_of(parts.begin(), parts.end(), [](auto const& each) { return each.Over; });
                if (!parts.empty()) pass(std::move(parts));
                return heard->Over = over;
            },
            [this, heard, alive, dispatcher, tell, folder]
            {
                dispatcher.TryEnqueue([this, heard, alive, tell, folder]
                {
                    if (!alive.lock()) return;
                    m_chores.erase(folder);
                    // It ended, or took too long, without saying that it was done.
                    if (!heard->Over) tell([](Value& message) { message.Set(L"over", true); message.Set(L"failed", true); });
                });
            });
    }

    void Conversations::TellHandOver(Conversation& conversation, std::wstring const& agent)
    {
        auto over = std::make_shared<Core::Chat::HandOver>();
        ReadThrough(conversation, [over](Items const& items) { over->Take(items); },
            [this, over, agent, id = conversation.Is.Id, folder = conversation.Is.Folder, names = conversation.Who().Names]
        {
            auto message = Link::Make(Link::Type::HandOver);
            message.Set(L"id", id);
            message.Set(L"agent", agent);
            message.Set(L"folder", folder);
            message.Set(L"text", over->Text({ [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }, folder, names }));
            m_send(message);
        });
    }

    // ----------------------------------------------------- what was allowed

    void Conversations::TellTokens(Value const& message)
    {
        auto id = TextOf(message, L"id");
        auto number = message.Find(L"project");
        auto project = static_cast<long long>(number ? number->AsNumber().value_or(0) : 0);
        auto answer = Link::Make(Link::Type::Tokens);
        answer.Set(L"id", id);
        answer.Set(L"project", static_cast<double>(project));
        answer.Set(L"counting", m_library->Counting());
        auto list = Value::MakeArray();
        std::set<std::wstring> of;
        for (auto const& each : m_store->Tokens(id, project))
        {
            list.Append(each.ToJson());
            of.insert(each.Of);
        }
        answer.Set(L"days", list);
        auto names = Value::MakeObject();
        if (project)
        {
            for (auto const& each : m_all)
                if (of.contains(each->Is.Id)) names.Set(each->Is.Id, each->Is.Title);
            if (of.contains(Core::Usage::Deleted)) names.Set(Core::Usage::Deleted, Strings::Get(L"TokensDeleted"));
        }
        else if (id.empty())
            for (auto const& each : m_projects)
                if (of.contains(std::to_wstring(each.Id))) names.Set(std::to_wstring(each.Id), Core::Chat::Visible(Strings::Project(each.Folder, true)));
        answer.Set(L"names", names);
        m_send(answer);
    }

    void Conversations::TellPermissions(Value const& message)
    {
        constexpr int Most = 300;
        auto answer = Link::Make(Link::Type::Permissions);
        if (auto number = message.Find(L"number"))
        {
            auto one = m_store->Logged(static_cast<long long>(number->AsNumber().value_or(0)));
            if (!one) return;
            answer.Set(L"answer", one->ToJson());
        }
        else
        {
            auto all = m_store->Logged(Most + 1);
            auto list = Value::MakeArray();
            for (int i = 0; i < Most && i < static_cast<int>(all.size()); ++i) list.Append(all[i].ToJson());
            answer.Set(L"answers", list);
            answer.Set(L"more", static_cast<int>(all.size()) > Most ? Most : 0);
        }
        m_send(answer);
    }

    void Conversations::OnCommitted(Value const& message)
    {
        auto commits = message.Find(L"commits"), ids = message.Find(L"ids");
        if (!commits || !ids) return;
        for (auto const& id : ids->Items())
        {
            auto conversation = Find(id.AsString().value_or(L""));
            if (!conversation || !conversation->With) continue;
            for (auto const& commit : commits->Items())
            {
                auto const& items = conversation->With->Items();
                if (std::any_of(items.begin(), items.end(), [&](auto const& each) { return each.Name == L"commit" && TextOf(each.Input, L"id") == TextOf(commit, L"id"); })) continue;
                conversation->With->Tell(L"commit", commit);
            }
            Later();
        }
    }
}
