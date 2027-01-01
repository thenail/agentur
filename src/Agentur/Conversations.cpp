#include "pch.h"
#include "Conversations.h"
#include "Central.h"
#include "Instructions.h"
#include "Ui/MainModel.h"
#include "Agents/Turns.h"
#include "Chat/Describe.h"
#include "CommandLine.h"
#include "Link.h"
#include "Native/Credentials.h"
#include "Native/Editor.h"
#include "Native/Git.h"
#include "Native/Shell.h"
#include "Strings.h"
#include "Times.h"
#include "Trace.h"
#include "Todo/TodoServer.h"

namespace Agentur
{
    namespace Agents = Core::Agents;
    namespace Transcript = Core::Agents::Claude::Transcript;
    using Core::Chat::Item;
    using Core::Json::TextOf;
    using Core::Json::Value;
    using Kind = Core::Chat::Kind;
    using State = Core::Chat::State;
    using namespace std::chrono_literals;

    namespace
    {
        /// Text comes in small pieces; the window gets it this often.
        constexpr auto Gather = 50ms;

        /// What a conversation asks about as it starts: as the user has chosen
        /// in Settings for a new one or one taken up again, or else as it was
        /// left. Asking about nothing ends with Agentur, not with a process
        /// that was idle (begun: since Agentur started), unless the user has
        /// chosen it in Settings for either.
        std::wstring ModeOf(Core::Store::ConversationRecord const& is, bool fresh, bool begun, Core::AppSettings const& settings)
        {
            constexpr auto bypass = L"bypassPermissions";
            auto chosen = settings.Modes.find(is.Agent);
            if (chosen != settings.Modes.end())
                if (auto const& mode = fresh ? chosen->second.New : chosen->second.Continued; !mode.empty()) return mode;
            if (fresh) return {};
            bool kept = begun || (chosen != settings.Modes.end() && (chosen->second.New == bypass || chosen->second.Continued == bypass));
            return is.Mode == bypass && !kept ? std::wstring{} : is.Mode;
        }

        /// The commands that the agent runs now, in the foreground and in the
        /// background, by their items: the chat's rings show what each has
        /// started (Core::Usage::Group::Commands).
        std::vector<Core::Usage::Command> CommandsOf(Core::Agents::Session const* session)
        {
            std::vector<Core::Usage::Command> commands;
            if (!session) return commands;
            // The agent may start one a moment before it tells of it. From 1601
            // in hundreds of nanoseconds, not from 1970 in milliseconds.
            auto since = [](double started)
            {
                constexpr double Before = 2000, From1601 = 11'644'473'600'000;
                return static_cast<long long>((started - Before + From1601) * 10'000);
            };
            auto const& items = session->Items();
            std::set<std::wstring> background;
            for (auto const& item : items)
                if (item.Kind == Kind::Task && item.State == State::Running && !item.Removed) background.insert(item.Id);
            for (auto const& item : items)
            {
                if (item.Kind != Kind::Activity || item.Removed || item.Started <= 0 || !Core::Chat::IsCommand(item.Name)) continue;
                // One sent to the background stands as its task's card; the
                // call that started it has its time.
                if (auto task = TextOf(item.Details, L"task"); background.contains(task)) commands.push_back({ task, since(item.Started) });
                else if (item.State == State::Running) commands.push_back({ item.Id, since(item.Started) });
            }
            return commands;
        }

        constexpr auto Rounds = 1s;
        /// What is being written is stored this often, in ms.
        constexpr ULONGLONG KeepEvery = 2000;
        constexpr size_t LongestTitle = 60;
        constexpr int PageOf = 100;
        /// Of what another program has added, read at one time.
        constexpr long long AtOnce = 8 * 1024 * 1024;
        /// How often an agent is asked what it has, and how long it may take, in ms.
        constexpr ULONGLONG AskEvery = 60'000, AnswerWithin = 45'000;
        /// An agent may note the end of a turn a little after it has said so.
        constexpr double Slack = 5'000;

        std::wstring TitleFrom(std::wstring_view text)
        {
            auto start = text.find_first_not_of(L" \t\r\n");
            if (start == std::wstring_view::npos) return {};
            text.remove_prefix(start);
            text = text.substr(0, text.find_first_of(L"\r\n"));
            if (text.size() <= LongestTitle) return std::wstring(text);
            auto cut = text.substr(0, LongestTitle).find_last_of(L' ');
            return std::wstring(text.substr(0, cut == std::wstring_view::npos ? LongestTitle : cut)) + L"\x2026";
        }

        std::wstring Stem(std::wstring const& path)
        {
            auto name = path.substr(path.find_last_of(L'\\') + 1);
            return name.substr(0, name.rfind(L'.'));
        }

        bool Same(std::wstring const& a, std::wstring const& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

        bool Holds(std::wstring const& text, std::wstring const& what)
        {
            return what.empty() || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC, text.c_str(),
                                                   static_cast<int>(text.size()), what.c_str(), static_cast<int>(what.size()), nullptr, nullptr, nullptr, 0) >= 0;
        }

        Core::Chat::Setting Words(Core::Store::ConversationRecord const& is)
        {
            return { [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); }, is.Folder, Agents::Of(is.Agent).Names };
        }

        /// Whether the last turn ended with an error.
        bool EndedBadly(std::vector<Item> const& items)
        {
            for (auto item = items.rbegin(); item != items.rend() && item->Kind != Kind::User; ++item)
                if (item->Kind == Kind::Notice && item->State == State::Failed && !item->Removed) return true;
            return false;
        }

        /// What the agent said last in the last turn; empty when nothing.
        std::wstring LastWords(std::vector<Item> const& items)
        {
            for (auto item = items.rbegin(); item != items.rend(); ++item)
            {
                if (!item->Parent.empty() || item->Removed) continue;
                if (item->Kind == Kind::User) break;
                if ((item->Kind == Kind::Answer || item->Kind == Kind::Notice) && !item->Text.empty()) return item->Text;
            }
            return {};
        }

        /// The model and effort the session now has, as the menu names them:
        /// "Default" by the model it stands for.
        Value ChoiceOf(Agents::Session const& session)
        {
            auto models = session.Models();
            auto value = session.Model().empty() ? std::wstring(L"default") : session.Model();
            auto chosen = std::find_if(models.begin(), models.end(), [&](auto const& each) { return each.Value == value; });
            std::wstring name = chosen != models.end() ? chosen->Name : value;
            if (chosen != models.end() && value == L"default")
                for (auto const& each : models)
                    if (each.Value != value && !each.Resolved.empty() && each.Resolved == chosen->Resolved) name = each.Name;
            auto choice = Value::MakeObject();
            choice.Set(L"model", name);
            if (!session.Effort().empty()) choice.Set(L"effort", session.Effort());
            return choice;
        }
    }

    Conversations::Conversations(winrt::Windows::System::DispatcherQueue const& dispatcher, Core::AppSettings const& settings,
                                 std::function<void(Value const&)> send)
        : m_dispatcher(dispatcher), m_settings(settings), m_send(std::move(send)), m_reader(std::make_unique<Worker>(THREAD_PRIORITY_ABOVE_NORMAL))
    {
        // The window gets more from Windows while the user is in it, but this
        // process, which answers it, does not. On a busy PC it was that wait
        // one saw when choosing a conversation. It seldom has much to do.
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        m_run = std::to_wstring(static_cast<long long>(Core::Time::Now())) + L".";
        m_resources = std::make_unique<Resources>(m_dispatcher, [this]
        {
            std::vector<Native::Gauge::Agent> running;
            for (auto const& each : m_all)
                if (each->Process) running.push_back({ each->Is.Id, each->Is.Project, each->Generation, each->Process->In(), CommandsOf(each->With.get()) });
            return running;
        }, [this]
        {
            static std::vector<std::wstring> const data = []
            {
                std::vector<std::wstring> all;
                for (auto name : { L"LOCALAPPDATA", L"APPDATA" })
                {
                    wchar_t folder[MAX_PATH]{};
                    if (auto length = GetEnvironmentVariableW(name, folder, MAX_PATH); length && length < MAX_PATH) all.emplace_back(folder);
                }
                return all;
            }();
            Core::Usage::Folders folders;
            for (auto const& each : m_projects)
                if (!each.Hidden) Core::Usage::AddFolders(folders, each.Id, each.Folder, data);
            return folders;
        }, m_send);
        m_resources->RunsOut = [this](long long project)
        {
            for (auto const& each : m_projects)
                if (each.Id == project && MemoryRunsOut) MemoryRunsOut(project, Strings::Project(each.Folder));
        };
        m_flush = m_dispatcher.CreateTimer();
        m_flush.Interval(Gather);
        m_flush.IsRepeating(false);
        m_flush.Tick([this, alive = std::weak_ptr(m_alive)](auto&&, auto&&) { if (alive.lock()) Flush(); });
        m_rounds = m_dispatcher.CreateTimer();
        m_rounds.Interval(Rounds);
        m_rounds.Tick([this, alive = std::weak_ptr(m_alive)](auto&&, auto&&) { if (alive.lock()) LookAround(); });
        m_updates = m_dispatcher.CreateTimer();
        m_updates.Interval(1h);
        m_updates.Tick([this, alive = std::weak_ptr(m_alive)](auto&&, auto&&) { if (alive.lock()) UpdateTools(); });
        m_updates.Start();

        auto path = Core::Store::Store::DefaultPath();
        for (int time = 0; !m_store; ++time)
            try
            {
                m_store = std::make_unique<Core::Store::Store>(time < 2 ? path : L":memory:");
            }
            catch (Core::Store::StoreError const& e)
            {
                Trace::Log(L"store: " + e.Message);
                if (time > 1) throw;
                // Broken: put aside, never deleted, and a new one begun. One
                // from a newer Agentur is left for it.
                if (time == 0 && e.Message.find(L"newer") == std::wstring::npos)
                    MoveFileExW(path.c_str(), (path + L".broken-" + std::to_wstring(static_cast<long long>(Core::Time::Now()))).c_str(), 0);
                else time = 1;
            }

        std::vector<Library::File> files;
        std::set<std::wstring> folders;
        Safely([&]
        {
            m_projects = m_store->Projects();
            // "All projects" is always there.
            if (Core::Central::Make())
            {
                auto central = m_store->ProjectFor(Core::Central::Folder());
                if (central.Hidden || !central.Position)
                {
                    central.Hidden = false;
                    central.Position = Core::Ui::Project::Kept;
                    m_store->Put(central);
                    m_projects = m_store->Projects();
                }
            }
            m_rooms = m_store->Rooms();
            m_chosenModels = m_settings.Models;
            m_chosenModes = m_settings.Modes;
            for (auto const& agent : Agents::All())
            {
                auto modes = Value::MakeArray();
                for (auto const& mode : agent.Modes)
                {
                    auto entry = Value::MakeObject();
                    entry.Set(L"value", mode);
                    entry.Set(L"name", L"");
                    modes.Append(entry);
                }
                if (!agent.Modes.empty()) m_modes[agent.Id] = modes;
            }
            for (auto const& [agent, lists] : m_store->Choices())
            {
                if (auto models = Core::Json::Parse(lists.first)) m_models[agent] = std::move(*models);
                if (auto modes = Core::Json::Parse(lists.second)) m_modes[agent] = std::move(*modes);
            }
            m_totals = m_store->Totals();
            m_copies = m_store->Worktrees();
            for (auto& record : m_store->Conversations())
            {
                m_numbered = (std::max)(m_numbered, _wtoi(record.Id.c_str() + 1));
                if (!record.File.empty()) files.push_back({ record.File, record.FileSize, record.FileTime, {} });
                m_all.push_back(std::make_unique<Conversation>());
                m_all.back()->Is = std::move(record);
            }
            for (auto const& [id, session] : m_store->Deleted())
            {
                m_numbered = (std::max)(m_numbered, _wtoi(id.c_str() + 1));
                m_deleted.insert(session);
            }
            for (auto const& project : m_projects) folders.insert(project.Folder);
            // Not sent by itself: the user may have thought better of it since.
            for (auto& [id, waits] : m_store->Waiting())
                if (auto conversation = Find(id))
                {
                    conversation->Waits = std::move(waits);
                    conversation->Held = true;
                }
            // Pictures that no message has any more.
            std::set<std::wstring> used;
            auto add = [&](Agents::Message const& message) { for (auto const& file : message.Files) used.insert(file.Path); };
            for (auto const& [id, draft] : m_store->Drafts()) add(draft);
            for (auto const& each : m_all) for (auto const& message : each->Waits) add(message);
            auto place = Core::AppSettings::AttachmentsDirectory();
            WIN32_FIND_DATAW found{};
            HANDLE search = FindFirstFileW((place + L"\\*").c_str(), &found);
            if (search != INVALID_HANDLE_VALUE)
            {
                do
                    if (auto path = place + L"\\" + found.cFileName; !(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !used.contains(path)) DeleteFileW(path.c_str());
                while (FindNextFileW(search, &found));
                FindClose(search);
            }
        });
        m_resources->Limit(m_projects);
        m_terminals = std::make_unique<Terminals>(m_dispatcher, [this](Core::Store::ProjectRecord const& project) { return m_resources->JobsFor(project, {}); },
                                                  [this](std::function<void(Core::Store::Store&)> const& work) { Safely([&] { work(*m_store); }); }, m_send);
        for (auto const& [terminal, id] : m_terminals->Tied())
        {
            if (auto conversation = Find(id)) conversation->Terminal = terminal;
            // Nothing was said in it, so it was not kept, and its id will be another's.
            else m_terminals->Tie(terminal, {});
        }
        m_terminals->Projects(m_projects, m_gone);
        ForsakeCopies();
        for (auto const& agent : Agents::All()) m_tools[agent.Id];

        auto post = [this, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher](auto work)
        {
            dispatcher.TryEnqueue([alive, work = std::move(work)]() mutable { if (alive.lock()) work(); });
        };
        m_library = std::make_unique<Library>(std::move(files), std::move(folders), Library::Events{
            [this, post](Library::Seen seen) { post([this, seen = std::move(seen)] { OnLooked(seen); }); },
            [this, post](std::map<std::wstring, unsigned long> running) { post([this, running = std::move(running)] { OnRunning(running); }); },
            [this, post](std::wstring id, double input, double output)
            {
                post([this, id, input, output]
                {
                    m_totals[id] = { input, output };
                    if (auto conversation = Find(id)) Tell(*conversation);
                });
            } });

#ifdef _DEBUG
        if (auto recording = CommandLine::Value(L"--fake-agent"))
        {
            auto folder = Native::Shell::ExecutablePath();
            for (int up = 0; up < 2; ++up) folder.resize(folder.find_last_of(L'\\'));
            for (auto const& agent : Agents::All()) m_tools[agent.Id].Path = folder + L"\\FakeAgent.exe";
            m_recording = *recording;
            return;
        }
#endif
        for (auto const& agent : Agents::All()) FindTool(agent.Id);
    }

    Conversations::~Conversations()
    {
        m_terminals.reset();
        m_alive.reset();
        m_flush.Stop();
        m_rounds.Stop();
        m_library.reset();
        Native::Git::Stop();
        m_reader.reset();
        m_copier.reset();
        m_lists.clear();
        for (auto& conversation : m_all)
        {
            if (!conversation->With) continue;
            if (conversation->Process)
            {
                conversation->Process.reset();
                conversation->With->Ended({});
                Cover(*conversation);
            }
            for (auto const& item : conversation->With->TakeChanged()) conversation->Unkept.insert(item.Id);
            KeepItems(*conversation, true);
            Keep(*conversation);
        }
    }

    void Conversations::Safely(std::function<void()> const& work)
    {
        try
        {
            work();
        }
        catch (Core::Store::StoreError const& e)
        {
            Trace::Log(L"store: " + e.Message);
        }
    }

    Conversations::Conversation* Conversations::Find(std::wstring const& id)
    {
        for (auto& conversation : m_all)
            if (conversation->Is.Id == id) return conversation.get();
        return nullptr;
    }

    Conversations::Conversation* Conversations::FindSession(std::wstring const& session)
    {
        if (!session.empty())
            for (auto& conversation : m_all)
                if (conversation->Is.SessionId == session) return conversation.get();
        return nullptr;
    }

    // ------------------------------------------------------ with the agent

    void Conversations::Keep(std::wstring const& folder)
    {
        long long id = 0;
        Safely([&]
        {
            id = m_store->ProjectFor(WholeOf(folder)).Id;
            m_projects = m_store->Projects();
        });
        ShowProject(id);
        TellProjects();
    }

    void Conversations::ShowProject(long long id)
    {
        for (auto& each : m_projects)
            if (each.Id == id && (each.Hidden || !each.Position))
            {
                each.Hidden = false;
                if (!each.Position) each.Position = Core::Ui::Project::Kept;
                Safely([&] { m_store->Put(each); });
                // Its conversations can be searched now.
                IndexAll();
            }
    }

    bool Conversations::IsHidden(long long project) const
    {
        return std::any_of(m_projects.begin(), m_projects.end(), [&](auto const& each) { return each.Id == project && each.Hidden; });
    }

    void Conversations::New(std::wstring const& folder, std::wstring const& agent, bool show, std::wstring const& terminal)
    {
        auto empty = std::find_if(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Terminal == terminal && (each->Empty() || !terminal.empty()); });
        // A terminal has one, also when the window that asks is a new one.
        if (empty != m_all.end() && !(*empty)->Empty()) return Tell(**empty, true);
        if (empty == m_all.end())
        {
            m_all.push_back(std::make_unique<Conversation>());
            empty = m_all.end() - 1;
            (*empty)->Is.Id = NewId();
            (*empty)->Terminal = terminal;
            (*empty)->Is.Hidden = !terminal.empty();
        }
        // Its agent is told which terminal it is about.
        if (!terminal.empty()) m_terminals->Tie(terminal, (*empty)->Is.Id);
        auto& conversation = **empty;
        auto who = Agents::Of(agent).Id;
        if (!Same(conversation.Is.Folder, folder) || conversation.Is.Agent != who)
        {
            conversation.Is.Agent = who;
            conversation.Is.SessionId.clear();
            conversation.Is.Mode.clear();
            Safely([&] { conversation.Is.Project = m_store->ProjectFor(WholeOf(folder)).Id; m_projects = m_store->Projects(); });
            conversation.Is.Folder = folder;
            conversation.Is.Created = conversation.Is.Used = Core::Time::Now();
            // As the user has chosen, or else as the agent's last one in the project was left.
            Record const* last = nullptr;
            for (auto const& each : m_all)
                if (each != *empty && each->Is.Ran && each->Is.Agent == who && each->Is.Project == conversation.Is.Project && (!last || each->Is.Used > last->Used)) last = &each->Is;
            conversation.Is.Model = last ? last->Model : L"";
            conversation.Is.Effort = last ? last->Effort : L"";
            if (auto chosen = m_settings.Models.find(who); chosen != m_settings.Models.end())
            {
                conversation.Is.Model = chosen->second.Model;
                conversation.Is.Effort = chosen->second.Effort;
            }
            ++conversation.Generation;
            conversation.Process.reset();
            conversation.With.reset();
            ForsakeCopies();
        }
        Begin(conversation);
        // Now, not at the first message: starting takes seconds.
        EnsureProcess(conversation);
        Tell(conversation, show);
    }

    void Conversations::LeaveClosedTerminals()
    {
        std::vector<std::wstring> unused;
        for (auto const& each : m_all)
        {
            if (each->Terminal.empty() || m_terminals->Has(each->Terminal)) continue;
            each->Terminal.clear();
            if (each->Empty())
            {
                unused.push_back(each->Is.Id);
                continue;
            }
            // Still at work, it must be seen somewhere.
            if (each->Busy()) each->Is.Hidden = false;
            Keep(*each);
            Tell(*each);
        }
        for (auto const& id : unused)
            if (auto conversation = Find(id)) Delete(*conversation);
    }

    void Conversations::Begin(Conversation& conversation)
    {
        conversation.LastUsed = GetTickCount64();
        m_rounds.Start();
        auto& is = conversation.Is;
        if (!conversation.Process && is.Ran && !conversation.Elsewhere)
            while (conversation.Is.ReadTo < Transcript::SizeOf(is.File))
            {
                auto before = is.ReadTo;
                Follow(conversation);
                if (is.ReadTo == before) break;
            }
        if (conversation.With) return;

        Items known;
        if (conversation.Reader)
            for (auto const& item : conversation.Reader->Items())
                if (item.Id == Core::Chat::TodoNow) known = { item };
        if (!std::exchange(is.Ran, true) && !is.File.empty())
        {
            is.History = is.File;
            is.HistoryTo = is.ReadTo = Transcript::SizeOf(is.File);
        }
        conversation.Reader.reset();
        Safely([&]
        {
            if (!known.empty()) m_store->PutItem(is.Id, known[0]);
            // What the agent tells again must not come twice.
            else if (!conversation.Who().HasFiles) known = m_store->ItemsBefore(is.Id, 0, PageOf).Items;
            if (std::any_of(known.begin(), known.end(), [](auto const& item) { return item.Id == Core::Chat::TodoNow; })) return;
            if (auto todo = m_store->Item(is.Id, Core::Chat::TodoNow)) known.push_back(*todo);
        });

        if (!conversation.Who().HasFiles) Settle(known, State::Stopped);

        auto raw = &conversation;
        conversation.With = conversation.Who().Make([raw](std::string const& line) { return raw->Process && raw->Process->Write(line); });
        auto& session = *conversation.With;
        session.Load(is.SessionId, m_run + std::to_wstring(++m_begun) + L".", std::move(known));
        session.SetFolder(is.Folder);
        session.SetRooms(m_rooms);
        if (!is.Model.empty()) session.SetModel(is.Model);
        if (!is.Effort.empty()) session.SetEffort(is.Effort);
        if (auto mode = ModeOf(is, conversation.Empty(), conversation.Begun, m_settings); !mode.empty()) session.SetMode(mode);
        conversation.Begun = true;
        if (auto context = Core::Json::Parse(is.Context)) session.SetContext(Core::Chat::Context::FromJson(*context));
        conversation.WasWorking = false;
    }

    void Conversations::EnsureProcess(Conversation& conversation)
    {
        if (conversation.Process) return;
        conversation.Problem.clear();
        auto const& tool = ToolOf(conversation);
        if (tool.Path.empty())
        {
            if (tool.Looking) return;
            conversation.Problem = L"noAgent";
            // It may have been installed since.
            FindTool(conversation.Is.Agent);
            return;
        }

        Native::ChildProcess::Options options;
        options.Program = tool.Path;
        auto& session = *conversation.With;
        // A copy has no id of its own before it has begun.
        bool fork = session.Id().empty() && !conversation.Is.History.empty();
        auto launch = conversation.Who().Start(session, fork ? Stem(conversation.Is.History) : L"");
        // Of the project, also when it works in a copy of it.
        auto project = conversation.Is.Folder;
        Core::Store::ProjectRecord const* record = nullptr;
        for (auto const& each : m_projects)
            if (each.Id == conversation.Is.Project)
            {
                project = each.Folder;
                record = &each;
            }
        auto self = Native::Shell::ExecutablePath();
        bool central = Core::Central::Is(project);
        auto todo = self.substr(0, self.find_last_of(L'\\') + 1) + L"agentur-todo.exe";
        std::wstring rules;
        if (auto join = conversation.Who().WithProjects; join && central)
        {
            std::vector<std::wstring> folders;
            for (auto const& each : m_projects)
                if (!each.Hidden && !Core::Central::Is(each.Folder) && !m_gone.contains(each.Folder) && m_settings.Trusts(each.Folder)) folders.push_back(each.Folder);
            auto about = Core::Central::About(folders);
            for (auto& each : join(folders, about)) launch.Arguments.push_back(std::move(each));
            rules = Core::AppSettings::DefaultDirectory() + L"\\agent-rules-projects";
            if (conversation.Who().RulesVariable.empty() || !Core::Central::WriteRules(rules, about)) rules.clear();
        }
        // Each project has its own list, and here there is none.
        else if (auto with = conversation.Who().WithTodo; with && !central && GetFileAttributesW(todo.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            // And who works beside it in the folder (Conversations.Others.cpp).
            auto others = Core::Json::Value::MakeObject();
            others.Set(Core::Others::ServerName, Core::Others::ServerEntry(todo, Core::AppSettings::DefaultDirectory(), conversation.Is.Id, conversation.Is.Folder));
            Introduce(conversation);
            with(Core::Todo::ServerSettings(todo, project, others), launch);
            rules = Core::AppSettings::DefaultDirectory() + L"\\agent-rules";
            if (conversation.Who().RulesVariable.empty() || !Core::Todo::WriteRules(rules) || !Core::Others::WriteRules(rules)) rules.clear();
        }
        // What the user has given Agentur for the project, and more folders to
        // read in (DESIGN.md section 5, "What the agents read").
        if (record && !central)
        {
            auto about = Core::Instructions::About(record->Instructions);
            std::vector<std::wstring> folders;
            for (auto const& each : record->Folders)
                if (auto is = GetFileAttributesW(each.c_str()); is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY)) folders.push_back(each);
            if (auto join = conversation.Who().WithProjects; join && (!folders.empty() || !about.empty()))
                for (auto& each : join(folders, about)) launch.Arguments.push_back(std::move(each));
            if (!conversation.Who().RulesVariable.empty())
            {
                // Its own, since another project has other instructions.
                auto own = Core::AppSettings::DefaultDirectory() + L"\\project-rules\\" + std::to_wstring(record->Id);
                if (Core::Instructions::WriteRules(own, about) && !about.empty()) rules += (rules.empty() ? L"" : L",") + own;
            }
        }
        if (!rules.empty())
        {
            // Beside the user's own.
            auto const& name = conversation.Who().RulesVariable;
            std::wstring own(32767, L'\0');
            own.resize(GetEnvironmentVariableW(name.c_str(), own.data(), static_cast<DWORD>(own.size())));
            launch.Environment.emplace_back(name, own.empty() ? rules : own + L"," + rules);
        }
        if (m_recording.empty()) options.Arguments = std::move(launch.Arguments);
        else options.Arguments = { m_recording };
        options.Folder = conversation.Is.Folder;
        options.Environment = std::move(launch.Environment);
        if (auto const& who = conversation.Who(); !who.KeyVariable.empty())
            if (auto key = Native::Credentials::Read(who.Id)) options.Environment.emplace_back(who.KeyVariable, *key);
        auto post = [this, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher](auto work)
        {
            dispatcher.TryEnqueue([alive, work = std::move(work)] { if (alive.lock()) work(); });
        };
        auto id = conversation.Is.Id;
        auto generation = ++conversation.Generation;
        options.Line = [this, post, id, generation](std::string_view line)
        {
            post([this, id, generation, line = std::string(line)] { OnLine(id, generation, line); });
        };
        options.Closed = [this, post, id, generation] { post([this, id, generation] { OnClosed(id, generation); }); };
        for (auto const& project : m_projects)
            if (project.Id == conversation.Is.Project) options.Within = m_resources->JobsFor(project, options.Program);

        auto process = std::make_unique<Native::ChildProcess>(std::move(options));
        if (!process->Started())
        {
            Trace::Log(conversation.Is.Agent + L": could not start (" + std::to_wstring(process->Error()) + L")");
            session.Ended({});
            Later();
            return;
        }
        Trace::Log(conversation.Is.Agent + L": started for " + id + (process->Unlimited() ? L", without limits (" + std::to_wstring(process->Error()) + L")" : L""));
        conversation.Covered = false;
        conversation.Process = std::move(process);
        session.Start();
        m_resources->Changed();
    }

    void Conversations::EndProcess(Conversation& conversation)
    {
        if (!conversation.Process) return;
        ++conversation.Generation;
        conversation.Process.reset();
        m_resources->Changed();
        conversation.With->Ended({});
        conversation.OnlyLooking = false;
        Cover(conversation);
        Keep(conversation);
        Later();
    }

    void Conversations::Cover(Conversation& conversation)
    {
        auto& is = conversation.Is;
        // The last it wrote in its file may have come after the last it said.
        if (!is.File.empty()) is.ReadTo = Transcript::SizeOf(is.File);
        else if (!conversation.Who().HasFiles && conversation.Covered) is.ReadTo = static_cast<long long>(Core::Time::Now() + Slack);
    }

    void Conversations::OnLine(std::wstring const& id, int generation, std::string const& line)
    {
        auto conversation = Find(id);
        if (!conversation || conversation->Generation != generation) return;
        conversation->With->Receive(line);
        if (auto limits = conversation->With->TakeLimits(); !limits.empty()) OnLimits(conversation->Is.Agent, limits);
        conversation->LastUsed = GetTickCount64();
        Later();
    }

    void Conversations::OnClosed(std::wstring const& id, int generation)
    {
        auto conversation = Find(id);
        if (!conversation || conversation->Generation != generation || !conversation->Process) return;
        auto code = conversation->Process->Wait(1000);
        Trace::Log(conversation->Is.Agent + L": ended for " + id + L" (" + (code ? std::to_wstring(*code) : L"still running") + L")");
        conversation->With->Ended(Core::Json::FromUtf8(conversation->Process->ErrorOutput()));
        conversation->Process.reset();
        m_resources->Changed();
        // Not again and again, when it cannot be taken up.
        if (std::exchange(conversation->OnlyLooking, false)) conversation->Covered = true;
        Cover(*conversation);
        Keep(*conversation);
        Later();
    }

    void Conversations::Fork(Conversation& from)
    {
        if (from.Is.File.empty()) return;
        auto made = std::make_unique<Conversation>();
        auto& is = made->Is;
        is = from.Is;
        is.Id = NewId();
        // Claude calls it the same as the first.
        is.Title = Strings::Format(L"CopyTitle", { is.Title });
        is.Renamed = true;
        is.SessionId.clear();
        is.History = from.Is.File;
        is.HistoryTo = Transcript::SizeOf(is.History);
        is.File.clear();
        is.FileSize = is.FileTime = is.ReadTo = 0;
        is.Ran = true;
        is.Pinned = is.Hidden = is.Unread = is.Failed = false;
        is.Created = is.Used = Core::Time::Now();
        m_all.push_back(std::move(made));
        Keep(*m_all.back());
        Tell(*m_all.back(), true);
    }

    void Conversations::Delete(Conversation& conversation)
    {
        auto is = conversation.Is;
        if (conversation.Process)
        {
            conversation.With->Stop();
            EndProcess(conversation);
        }
        if (conversation.With && !conversation.With->Id().empty()) is.SessionId = conversation.With->Id();
        for (auto const& each : conversation.Waits) Forget(each);
        // The agent's own copy is not ours to delete; it is not listed again.
        if (!is.SessionId.empty()) m_deleted.insert(is.SessionId);
        Safely([&] { m_store->Delete(is); });
        m_totals.erase(is.Id);
        std::erase_if(m_all, [&](auto const& each) { return each->Is.Id == is.Id; });
        Trace::Log(L"store: deleted " + is.Id);
        IndexAll();
        auto message = Link::Make(Link::Type::Deleted);
        message.Set(L"id", is.Id);
        m_send(message);
        if (Changed) Changed();
    }

    // ------------------------------------------------ from the window

    bool Conversations::Take(std::wstring const& type, Value const& message)
    {
        using namespace Link::Type;
        auto id = TextOf(message, L"id");
        // Before it too: a shell may have ended by itself, and a new one gets its id.
        LeaveClosedTerminals();
        if (m_terminals->Take(type, message))
        {
            LeaveClosedTerminals();
            return true;
        }
        if (type == Link::Type::Show)
        {
            Show(id, TextOf(message, L"at"));
            return true;
        }
        if (type == Link::Type::OnShow)
        {
            std::set<std::wstring> ids;
            if (auto all = message.Find(L"ids"))
                for (auto const& each : all->Items()) ids.insert(each.AsString().value_or(L""));
            OnShow(ids);
            return true;
        }
        if (type == Link::Type::Search)
        {
            Safely([&] { Search(message); });
            return true;
        }
        if (type == Link::Type::Seen)
        {
            std::set<std::wstring> ids;
            if (auto all = message.Find(L"ids"))
                for (auto const& each : all->Items()) ids.insert(each.AsString().value_or(L""));
            for (auto const& each : m_all)
            {
                each->Seen = ids.contains(each->Is.Id);
                if (each->Seen) each->Missed = false;
            }
            if (Changed) Changed();
            return true;
        }
        if (type == Link::Type::Committed)
        {
            OnCommitted(message);
            return true;
        }
        if (type == NewWorktree)
        {
            MakeCopy(TextOf(message, L"folder"), TextOf(message, L"name"), TextOf(message, L"branch"), Core::Json::IsSet(message, L"remote"));
            return true;
        }
        if (type == Link::Type::WatchUse)
        {
            m_resources->Watch(Core::Json::IsSet(message, L"on"));
            return true;
        }
        if (type == OrderProjects || type == CloseProject || type == HideProject || type == LimitProject || type == ShapeProject)
        {
            Safely([&]
            {
                m_store->Together([&]
                {
                    auto number = [](Value const* value) { return value ? static_cast<long long>(value->AsNumber().value_or(0)) : 0; };
                    auto project = number(message.Find(L"project"));
                    auto order = message.Find(L"projects");
                    for (auto& each : m_projects)
                    {
                        auto before = each;
                        if (order)
                        {
                            each.Position = each.Position ? Core::Ui::Project::Kept : 0;
                            for (size_t i = 0; i < order->Items().size(); ++i)
                                if (number(&order->Items()[i]) == each.Id) each.Position = static_cast<int>(i) + 1;
                        }
                        else if (each.Id != project) continue;
                        else if (type == CloseProject) each.Closed = Core::Json::IsSet(message, L"on");
                        else if (type == LimitProject)
                        {
                            each.CpuLimit = Core::AppSettings::CpuLimitOf(static_cast<int>(number(message.Find(L"cpuLimit"))));
                            each.MemoryLimit = (std::max)(0, static_cast<int>(number(message.Find(L"memoryLimit"))));
                            each.FullSpeed = Core::Json::IsSet(message, L"fullSpeed");
                        }
                        // What its agents are given the next time they start.
                        else if (type == ShapeProject)
                        {
                            if (auto folders = message.Find(L"folders")) each.Folders = Core::Ui::FoldersFromJson(folders);
                            if (auto text = message.Find(L"instructions")) each.Instructions = text->AsString().value_or(L"");
                        }
                        else each.Hidden = true;
                        if (!(each == before)) m_store->Put(each);
                    }
                });
            });
            if (type == LimitProject) m_resources->Limit(m_projects);
            TellProjects();
            return true;
        }
        if (type == LookAtAgents)
        {
            for (auto const& agent : Agents::All()) FindTool(agent.Id);
            return true;
        }
        if (type == Link::Type::LookAtPlans)
        {
            m_plansWanted = true;
            this->LookAtPlans();
            return true;
        }
        if (type == Link::Type::LookAtReport)
        {
            this->LookAtReport(TextOf(message, L"agent"));
            return true;
        }
        if (type == Link::Type::LookAtServers || type == Link::Type::SwitchServer)
        {
            auto project = message.Find(L"project");
            auto number = project ? static_cast<long long>(project->AsNumber().value_or(0)) : 0;
            if (type == Link::Type::LookAtServers) this->LookAtServers(number);
            else this->SwitchServer(number, TextOf(message, L"agent"), TextOf(message, L"server"), Core::Json::IsSet(message, L"on"));
            return true;
        }
        if (type == SetUpAgent)
        {
            SetUp(TextOf(message, L"agent"), TextOf(message, L"what"));
            return true;
        }
        if (type == Link::Type::Draft)
        {
            // An empty chat's is the same wherever it is.
            auto conversation = Find(id);
            // Deleted meanwhile.
            if (!conversation && !id.empty()) return true;
            // A terminal's has its own.
            Safely([&] { m_store->PutDraft(conversation && conversation->Empty() && conversation->Terminal.empty() ? L"" : id, Agents::Message::FromJson(message)); });
            return true;
        }

        if (type == Link::Type::DoChore)
        {
            std::vector<std::wstring> leave;
            if (auto list = message.Find(L"leave"))
                for (auto const& each : list->Items())
                    if (auto path = each.AsString(); path && !path->empty() && leave.size() < 1000) leave.push_back(*path);
            DoChore(TextOf(message, L"folder"), TextOf(message, L"what"), TextOf(message, L"language"), leave);
            return true;
        }
        if (type == Link::Type::Tokens)
        {
            Safely([&] { TellTokens(message); });
            return true;
        }
        if (type == Permissions)
        {
            Safely([&] { TellPermissions(message); });
            return true;
        }

        bool ours = false;
        for (auto known : { Link::Type::Say, Typing, SendWaiting, TakeBack, Stop, Answer, StopTask, SetModel, SetEffort, SetMode, Older, Newer, Steps, Rename, Pin, Link::Type::Read, Hide, Link::Type::Delete, Link::Type::Copy, Terminal, EndAgent, SetPhone, Edits, Link::Type::HandOver, CheckWorktree, RemoveWorktree })
            ours = ours || type == known;
        if (!ours) return false;

        if (m_terminals->Has(id))
        {
            // As a conversation; what is said under it goes with it.
            auto under = std::find_if(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Terminal == id; });
            if (type == Rename) m_terminals->Rename(id, TitleFrom(TextOf(message, L"title")));
            else if (type == Pin) m_terminals->Pin(id, Core::Json::IsSet(message, L"on"));
            else if (type == Hide) m_terminals->Hide(id, Core::Json::IsSet(message, L"on"));
            else if (type == Link::Type::Read && under != m_all.end())
            {
                (*under)->Is.Unread = false;
                Keep(**under);
                Tell(**under);
            }
            else if (type == Link::Type::Delete)
            {
                if (under != m_all.end()) Delete(**under);
                m_terminals->Delete(id);
            }
            LeaveClosedTerminals();
            return true;
        }
        auto found = Find(id);
        if (!found) return true;
        auto& conversation = *found;
        auto& is = conversation.Is;

        if (type == Older) SendOlder(conversation, TextOf(message, L"before"));
        else if (type == Newer) SendNewer(conversation, TextOf(message, L"after"));
        else if (type == Steps) SendSteps(conversation, TextOf(message, L"item"));
        else if (type == Link::Type::Copy) Fork(conversation);
        else if (type == Edits) Safely([&] { TellEdits(conversation, TextOf(message, L"path")); });
        else if (type == Link::Type::HandOver) Safely([&] { TellHandOver(conversation, TextOf(message, L"agent")); });
        else if (type == CheckWorktree) LookAtCopy(conversation);
        else if (type == RemoveWorktree) RemoveCopy(conversation, Core::Json::IsSet(message, L"branch"), TextOf(message, L"seen"));
        else if (type == Link::Type::Delete)
        {
            Delete(conversation);
            return true;
        }
        else if (type == EndAgent)
        {
            if (!conversation.Process) return true;
            Trace::Log(is.Agent + L": stopped with all it runs, for " + id);
            conversation.Held = !conversation.Waits.empty();
            conversation.With->Stop();
            EndProcess(conversation);
            Tell(conversation);
        }
        else if (type == SetPhone)
        {
            bool on = Core::Json::IsSet(message, L"on");
            if (!conversation.Who().Remote || conversation.Elsewhere || (!on && !conversation.With)) return true;
            Begin(conversation);
            conversation.OnlyLooking = false;
            if (on && conversation.Empty())
            {
                // It needs a name there, and a place on the left side here.
                is.Title = Strings::Get(L"PhoneTitle");
                is.Used = Core::Time::Now();
                if (IsHidden(is.Project)) ShowProject(is.Project);
                Keep(conversation);
                TellProjects();
            }
            conversation.With->SetRemote(on, is.Title);
            if (on) EnsureProcess(conversation);
            if (on && !conversation.Process) conversation.With->SetRemote(false, {});
            Later();
            Tell(conversation);
        }
        else if (type == Terminal)
        {
            // Not in two places at once.
            if (conversation.Busy() || is.SessionId.empty() || ToolOf(conversation).Path.empty()) return true;
            EndProcess(conversation);
            Native::Editor::InTerminal(ToolOf(conversation).Path, conversation.Who().InTerminal(is.SessionId), is.Folder);
        }
        else if (type == Link::Type::Read)
        {
            is.Unread = false;
            Keep(conversation);
            Tell(conversation);
        }
        else if (type == Rename || type == Pin || type == Hide)
        {
            if (type == Rename)
            {
                if (auto title = TitleFrom(TextOf(message, L"title")); !title.empty())
                {
                    is.Title = title;
                    is.Renamed = true;
                }
            }
            else if (type == Pin) is.Pinned = Core::Json::IsSet(message, L"on");
            else
            {
                is.Hidden = Core::Json::IsSet(message, L"on");
                if (is.Hidden && !conversation.Busy()) EndProcess(conversation);
            }
            Keep(conversation);
            Tell(conversation);
        }
        else if (type == TakeBack || type == SendWaiting)
        {
            auto& waits = conversation.Waits;
            auto one = std::find_if(waits.begin(), waits.end(), [&](auto const& each) { return each.Id == TextOf(message, L"message"); });
            // Sent meanwhile.
            if (one == waits.end()) return true;
            if (type == TakeBack)
            {
                if (!Core::Json::IsSet(message, L"keep")) Forget(*one);
                waits.erase(one);
                if (waits.empty()) conversation.Held = false;
            }
            else
            {
                if (conversation.Elsewhere) return true;
                if (conversation.With && conversation.With->CanGive())
                {
                    auto given = std::move(*one);
                    waits.erase(one);
                    // Its files stay until the next start: it may come back.
                    for (auto& file : given.Files) file.Load();
                    conversation.With->Give(std::move(given));
                    KeepWaits(conversation);
                    if (conversation.Shown && !conversation.AtEnd) Safely([&] { SendTail(conversation); });
                    Tell(conversation);
                    Later();
                    return true;
                }
                std::rotate(waits.begin(), one, one + 1);
                conversation.Held = false;
                if (ToolOf(conversation).Path.empty()) FindTool(is.Agent);
            }
            KeepWaits(conversation);
        }
        else if (conversation.Elsewhere) return true;
        else if (type == Link::Type::Say) Say(conversation, Agents::Message::FromJson(message));
        else if (type == Typing)
        {
            // Starting takes seconds, which are saved while the user writes.
            if (conversation.Process || m_gone.contains(is.Folder) || ToolOf(conversation).Path.empty()) return true;
            Begin(conversation);
            conversation.OnlyLooking = false;
            EnsureProcess(conversation);
            Tell(conversation);
        }
        else if (type == Stop && !conversation.With) conversation.Held = !conversation.Waits.empty();
        else
        {
            Begin(conversation);
            conversation.OnlyLooking = false;
            auto& session = *conversation.With;
            if (type == Stop)
            {
                conversation.Held = !conversation.Waits.empty();
                session.Stop();
            }
            else if (type == Answer)
            {
                auto item = TextOf(message, L"item");
                auto answer = message.Find(L"answer");
                auto open = std::find_if(session.Items().begin(), session.Items().end(), [&](auto const& each) { return each.Id == item; });
                if (answer && open != session.Items().end() && open->Kind == Kind::Request)
                    Safely([&]
                    {
                        m_store->Log(is.Id, Core::Time::Now(), open->Name, Core::Json::WriteCompact(open->Input), TextOf(*answer, L"choice"));
                    });
                // Said again as it is, so that the card does not stay greyed.
                if (!answer || !session.Answer(item, *answer)) SendTail(conversation);
            }
            else if (type == StopTask) session.StopTask(TextOf(message, L"item"));
            else if (type == SetModel || type == SetEffort)
            {
                auto before = std::pair(session.Model(), session.Effort());
                if (type == SetModel) session.SetModel(TextOf(message, L"model"));
                else session.SetEffort(TextOf(message, L"effort"));
                if (std::pair(session.Model(), session.Effort()) != before) session.Chose(ChoiceOf(session));
            }
            else if (type == SetMode)
            {
                auto mode = TextOf(message, L"mode");
                session.SetMode(mode);
                // What is waiting for permission is allowed, as all that comes after it will be.
                if (mode == L"bypassPermissions")
                {
                    std::vector<Item> open;
                    for (auto const& each : session.Items())
                        if (Core::Chat::IsOpenPermission(each)) open.push_back(each);
                    auto allow = Value::MakeObject();
                    allow.Set(L"choice", L"allow");
                    for (auto const& each : open)
                        if (session.Answer(each.Id, allow))
                            Safely([&] { m_store->Log(is.Id, Core::Time::Now(), each.Name, Core::Json::WriteCompact(each.Input), L"allow"); });
                }
            }
        }
        Tell(conversation);
        Later();
        return true;
    }

    // ------------------------------------------------- whose turn it is

    void Conversations::Say(Conversation& conversation, Agents::Message message)
    {
        if (message.Empty()) return;
        auto& is = conversation.Is;
        bool first = conversation.Empty();
        if (first) is.Title = TitleFrom(message.Text);
        if (is.Title.empty()) is.Title = message.Files.empty() ? Strings::Get(L"Untitled") : message.Files[0].Name;
        is.Used = Core::Time::Now();
        is.Failed = is.Unread = false;
        // A terminal's is under the terminal, and not on the left as well.
        is.Hidden = !conversation.Terminal.empty();
        // What the user has begun is to be found on the left.
        if (IsHidden(is.Project)) ShowProject(is.Project);
        if (ToolOf(conversation).Path.empty()) FindTool(is.Agent);

        // Up in the terminal, where the user looks.
        if (!conversation.Terminal.empty() && m_terminals) m_terminals->Say(conversation.Terminal, message.Text);

        message.Id = L"w" + m_run + std::to_wstring(++m_begun);
        auto& waits = conversation.Waits;
        if (waits.empty()) conversation.Since = is.Used;
        // Said after those that are held: it is what the user wants now, and
        // they follow.
        waits.insert(conversation.Held ? waits.begin() : waits.end(), std::move(message));
        conversation.Held = false;
        Go();
        // Before what waits, which belongs to it.
        Keep(conversation);
        KeepWaits(conversation);
        if (first) TellProjects();
        Tell(conversation);
    }

    int Conversations::Working() const
    {
        return static_cast<int>(std::count_if(m_all.begin(), m_all.end(), [](auto const& each) { return IsWorking(*each); }));
    }

    void Conversations::Go()
    {
        if (std::none_of(m_all.begin(), m_all.end(), [](auto const& each) { return !each->Waits.empty() && !each->Held; })) return;
        std::vector<Agents::Turn> turns;
        for (auto const& each : m_all)
        {
            bool free = !(each->With && each->With->Working()) && !each->Elsewhere && !ToolOf(*each).Path.empty();
            turns.push_back({ each->Is.Id, IsWorking(*each), free && !each->Waits.empty() && !each->Held, each->Since });
        }
        for (auto const& id : Agents::Next(turns, m_settings.MaxWorking)) Deliver(*Find(id));
    }

    void Conversations::Deliver(Conversation& conversation)
    {
        // All that waited, as one turn: the agent reads it as the user wrote it, in order.
        auto message = Agents::Together(std::exchange(conversation.Waits, {}));
        conversation.Since = Core::Time::Now();
        Begin(conversation);
        conversation.OnlyLooking = false;
        if (conversation.With->Broken()) EndProcess(conversation);
        EnsureProcess(conversation);
        auto own = message;
        for (auto& file : message.Files) file.Load();
        conversation.With->Say(std::move(message));
        // The conversation holds the pictures now.
        Forget(own);
        conversation.WasWorking = true;
        conversation.Is.Failed = false;
        KeepWaits(conversation);
        // What was looked at was further up.
        if (conversation.Shown && !conversation.AtEnd) Safely([&] { SendTail(conversation); });
        Later();
    }

    void Conversations::KeepWaits(Conversation& conversation)
    {
        Safely([&] { m_store->PutWaiting(conversation.Is.Id, conversation.Waits); });
    }

    void Conversations::Forget(Agents::Message const& message)
    {
        auto place = Core::AppSettings::AttachmentsDirectory() + L"\\";
        for (auto const& file : message.Files)
            if (file.Path.starts_with(place) && file.Path.find(L'\\', place.size()) == std::wstring::npos) DeleteFileW(file.Path.c_str());
    }

    // ------------------------------------------------- to the window

    Value Conversations::Status(Conversation const& conversation) const
    {
        auto const& is = conversation.Is;
        auto session = conversation.With.get();
        auto status = Value::MakeObject();
        status.Set(L"id", is.Id);
        if (!conversation.Terminal.empty()) status.Set(L"terminal", conversation.Terminal);
        status.Set(L"agent", is.Agent);
        status.Set(L"title", is.Title);
        status.Set(L"folder", is.Folder);
        status.Set(L"project", static_cast<double>(is.Project));
        status.Set(L"used", is.Used);
        status.Set(L"pinned", is.Pinned);
        status.Set(L"hidden", is.Hidden || conversation.Lost());
        status.Set(L"lost", conversation.Lost());
        status.Set(L"unread", is.Unread);
        status.Set(L"failed", is.Failed);
        status.Set(L"elsewhere", conversation.Elsewhere);
        status.Set(L"elsewhereWaits", conversation.Elsewhere && conversation.Reader && conversation.Reader->SeemsToWait());
        status.Set(L"elsewhereWorks", conversation.Elsewhere && conversation.Reader && conversation.Reader->SeemsAtWork());
        status.Set(L"since", session && session->Working() ? conversation.Since1970 : conversation.Elsewhere && conversation.Reader ? conversation.Reader->AtWorkSince() : 0.0);
        status.Set(L"writing", session && session->Working() ? std::floor(session->Writing()) : 0.0);
        if (auto total = m_totals.find(is.Id); total != m_totals.end())
        {
            status.Set(L"input", total->second.first);
            status.Set(L"output", total->second.second);
        }
        bool isQueued = !conversation.Waits.empty() && !conversation.Held && !conversation.Elsewhere;
        if (!conversation.Waits.empty())
        {
            auto waits = Value::MakeArray();
            for (auto const& each : conversation.Waits) waits.Append(each.ToJson());
            status.Set(L"waits", waits);
            status.Set(L"held", conversation.Held);
            status.Set(L"gives", session && session->CanGive() && !conversation.Elsewhere);
            if (isQueued && !(session && session->Working())) status.Set(L"atWork", Working());
        }
        status.Set(L"state", !session                ? (isQueued ? L"queued" : L"idle")
                             : session->Waiting()    ? L"waiting"
                             : session->Working()    ? L"working"
                             : isQueued              ? L"queued"
                             : session->HasWork()    ? L"background"
                             : !session->Ready() && (conversation.Process || (ToolOf(conversation).Looking && conversation.Empty())) ? L"starting"
                                                                                                                   : L"idle");
        if (auto doing = session ? session->Doing() : nullptr) status.Set(L"doing", TextOf(Core::Chat::Describe(*doing, Words(is)), L"line"));
        status.Set(L"problem", m_gone.contains(is.Folder) ? L"noFolder" : conversation.Problem);
        if (auto copy = CopyOf(is.Folder); copy && !copy->Branch.empty())
        {
            status.Set(L"worktree", copy->Branch);
            status.Set(L"base", copy->Base);
        }
        status.Set(L"runs", conversation.Process != nullptr);
        if (session && conversation.Process)
            if (auto text = session->Suggested(); !text.empty()) status.Set(L"suggested", text);
        status.Set(L"canCopy", !is.File.empty());
        status.Set(L"canPhone", conversation.Who().Remote);
        if (session && conversation.Remote())
        {
            status.Set(L"phone", session->Remote().Is == Agents::Remote::State::On ? L"on" : L"starting");
            status.Set(L"phoneUrl", session->Remote().Url);
        }
        if (session && session->Remote().Refused) status.Set(L"phoneRefused", true);
        status.Set(L"canFollow", conversation.Who().HasFiles);
        status.Set(L"mode", session ? session->Mode() : ModeOf(is, conversation.Empty(), conversation.Begun, m_settings));
        status.Set(L"model", session ? session->Model() : is.Model);
        status.Set(L"effort", session && !session->EffortInUse().empty() ? session->EffortInUse() : is.Effort);

        auto context = session ? session->Context() : Core::Chat::Context{};
        if (!session)
            if (auto stored = Core::Json::Parse(is.Context)) context = Core::Chat::Context::FromJson(*stored);
        if (!context.Room) context.Room = Core::Chat::RoomOf(m_rooms, context.Model);
        context.ByUse = !KeyOf(conversation.Who()).empty();
        status.Set(L"context", context.ToJson());

        if (!session && !conversation.Shown) return status;
        auto models = Value::MakeArray();
        if (session)
            for (auto const& model : session->Models())
            {
                auto entry = Value::MakeObject();
                entry.Set(L"value", model.Value);
                entry.Set(L"name", model.Name);
                entry.Set(L"auto", model.Auto);
                entry.Set(L"resolved", model.Resolved);
                auto efforts = Value::MakeArray();
                for (auto const& level : model.Efforts) efforts.Append(level);
                entry.Set(L"efforts", efforts);
                models.Append(entry);
            }
        bool said = !models.Items().empty();
        auto before = m_models.find(is.Agent);
        status.Set(L"models", !said && before != m_models.end() ? before->second : models);
        auto modes = Value::MakeArray();
        if (session)
            for (auto const& mode : session->Modes())
            {
                auto entry = Value::MakeObject();
                entry.Set(L"value", mode.Value);
                entry.Set(L"name", mode.Name);
                modes.Append(entry);
            }
        auto known = m_modes.find(is.Agent);
        status.Set(L"modes", !said && known != m_modes.end() ? known->second : modes);
        return status;
    }

    void Conversations::Tell(Conversation& conversation, bool show)
    {
        auto status = Status(conversation);
        if (conversation.With && !conversation.With->Models().empty())
        {
            auto const& agent = conversation.Is.Agent;
            auto models = Core::Json::WriteCompact(*status.Find(L"models")), modes = Core::Json::WriteCompact(*status.Find(L"modes"));
            if (models != Core::Json::WriteCompact(m_models[agent]) || modes != Core::Json::WriteCompact(m_modes[agent]))
            {
                m_models[agent] = *status.Find(L"models");
                m_modes[agent] = *status.Find(L"modes");
                Safely([&] { m_store->PutChoices(agent, models, modes); });
                TellAgents();
            }
        }
        auto text = Core::Json::ToUtf8(Core::Json::WriteCompact(status));
        if (!show && text == conversation.Told) return;
        conversation.Told = std::move(text);
        auto message = Link::Make(Link::Type::Conversation);
        message.Set(L"conversation", status);
        message.Set(L"show", show);
        m_send(message);
        if (Changed) Changed();
    }

    void Conversations::TellProjects()
    {
        auto projects = Value::MakeArray();
        for (auto const& project : m_projects)
        {
            auto each = Value::MakeObject();
            each.Set(L"id", static_cast<double>(project.Id));
            each.Set(L"folder", project.Folder);
            each.Set(L"position", project.Position);
            each.Set(L"closed", project.Closed);
            each.Set(L"hidden", project.Hidden);
            each.Set(L"gone", m_gone.contains(project.Folder));
            each.Set(L"cpuLimit", project.CpuLimit);
            each.Set(L"memoryLimit", project.MemoryLimit);
            each.Set(L"fullSpeed", project.FullSpeed);
            each.Set(L"folders", Core::Ui::FoldersToJson(project.Folders));
            each.Set(L"instructions", project.Instructions);
            projects.Append(each);
        }
        auto message = Link::Make(Link::Type::Projects);
        message.Set(L"projects", projects);
        m_send(message);
        if (m_terminals) m_terminals->Projects(m_projects, m_gone);
    }

    void Conversations::TellAll()
    {
        TellAgents();
        m_library->Look();
        m_resources->Tell();
        m_wantsLists = true;
        AskForLists();
        TellProjects();
        m_terminals->TellAll();
        auto all = Value::MakeArray();
        for (auto& conversation : m_all)
        {
            auto status = Status(*conversation);
            conversation->Told = Core::Json::ToUtf8(Core::Json::WriteCompact(status));
            all.Append(std::move(status));
        }
        auto message = Link::Make(Link::Type::Conversations);
        message.Set(L"conversations", all);
        Safely([&]
        {
            auto drafts = Value::MakeObject();
            for (auto const& [id, draft] : m_store->Drafts()) drafts.Set(id, draft.ToJson());
            message.Set(L"drafts", drafts);
        });
        m_send(message);
    }

    void Conversations::Settle(Items& items, State state)
    {
        for (auto& item : items)
        {
            if (item.State == State::Running) item.State = state;
            if (item.State == State::Open) item.State = State::Withdrawn;
        }
    }

    std::wstring Conversations::BeforeStored(Conversation const& conversation)
    {
        return conversation.Is.HistoryTo > 0 && !conversation.Is.History.empty() ? L"t:" + std::to_wstring(conversation.Is.HistoryTo) : L"";
    }

    void Conversations::Show(std::wstring const& id, std::wstring const& at)
    {
        auto conversation = Find(id);
        if (!conversation) return;
        conversation->Shown = conversation->AtEnd = true;
        ++conversation->Asked;
        conversation->CommandsTold.clear();
        TellCommands(*conversation);
        m_rounds.Start();
        LookInto(*conversation);
        AskForLists();
        if (std::exchange(conversation->Is.Unread, false)) Keep(*conversation);
        Tell(*conversation);
        Safely([&]
        {
            if (at.empty()) SendTail(*conversation);
            else SendAround(*conversation, at);
        });
    }

    void Conversations::OnShow(std::set<std::wstring> const& ids)
    {
        for (auto& each : m_all)
        {
            if (ids.contains(each->Is.Id)) continue;
            each->Shown = false;
            ++each->Asked;
            if (each->OnlyLooking && !each->Busy()) EndProcess(*each);
        }
    }

    void Conversations::TellCommands(Conversation& conversation)
    {
        auto& known = m_commands[conversation.Is.Agent];
        // One that has not begun gets those its agent last said.
        auto const& commands = conversation.With && !conversation.With->Commands().empty() ? conversation.With->Commands() : known;
        if (commands.empty() || commands == conversation.CommandsTold) return;
        conversation.CommandsTold = commands;
        auto list = Value::MakeArray();
        for (auto const& command : commands)
        {
            auto each = Value::MakeObject();
            each.Set(L"name", command.Name);
            each.Set(L"about", command.Description);
            each.Set(L"hint", command.Hint);
            list.Append(each);
        }
        known = conversation.CommandsTold;
        auto message = Link::Make(Link::Type::Commands);
        message.Set(L"id", conversation.Is.Id);
        message.Set(L"commands", list);
        m_send(message);
    }

    void Conversations::SendItems(Conversation const& conversation, wchar_t const* how, Items const& items,
                                  std::initializer_list<std::pair<wchar_t const*, std::wstring>> more)
    {
        auto list = Value::MakeArray();
        // The task list as it is now stands on the message box, wherever one
        // looks: from a page only when it is the end.
        bool reset = how && wcscmp(how, L"reset") == 0;
        std::optional<Item> todo;
        for (auto const& item : items)
            if (item.Id == Core::Chat::TodoNow) { if (!how || (reset && conversation.AtEnd)) todo = item; }
            else if (!how || !item.Removed) list.Append(item.ToJson());
        if (reset && !todo) Safely([&] { todo = m_store->Item(conversation.Is.Id, Core::Chat::TodoNow); });
        if (todo && (!how || !todo->Removed)) list.Append(todo->ToJson());
        auto message = Link::Make(Link::Type::Items);
        message.Set(L"id", conversation.Is.Id);
        message.Set(L"items", list);
        if (how) message.Set(how, true);
        for (auto const& [name, value] : more) message.Set(name, value);
        m_send(message);
    }

    void Conversations::ReadPage(Conversation const& conversation, std::function<Transcript::Page()> read,
                                 std::function<void(Conversation&, Transcript::Page&)> then)
    {
        m_reader->Post([this, read = std::move(read), then = std::move(then), id = conversation.Is.Id, asked = conversation.Asked,
                        alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher]
        {
            auto began = GetTickCount64();
            auto page = std::make_shared<Transcript::Page>(read());
            if (auto took = GetTickCount64() - began; took > 200) Trace::Log(L"library: a page took " + std::to_wstring(took) + L" ms");
            dispatcher.TryEnqueue([this, page, then, id, asked, alive]
            {
                if (!alive.lock()) return;
                if (auto conversation = Find(id); conversation && conversation->Asked == asked) Safely([&] { then(*conversation, *page); });
            });
        });
    }

    void Conversations::SendTail(Conversation& conversation)
    {
        conversation.AtEnd = true;
        auto const& is = conversation.Is;
        if (is.Ran || !conversation.Who().HasFiles)
        {
            KeepItems(conversation, true);
            if (!conversation.Process) Follow(conversation);
            auto page = m_store->ItemsBefore(is.Id, 0, PageOf);
            // One that nothing has been said in is not in the store.
            if (conversation.Empty() && conversation.With) page.Items = conversation.With->Items();
            if (!page.Items.empty() || is.HistoryTo == 0)
            {
                if (!conversation.Process && !conversation.Elsewhere) Settle(page.Items, State::Stopped);
                SendItems(conversation, L"reset", page.Items, { { L"before", page.Before ? L"s:" + std::to_wstring(page.From) : BeforeStored(conversation) } });
                return;
            }
        }
        ReadPage(conversation, [file = conversation.HistoryFile(), end = is.Ran ? is.HistoryTo : Transcript::SizeOf(is.File)]
        {
            return Transcript::Before(file, end, PageOf);
        }, [this](Conversation& conversation, Transcript::Page& page)
        {
            auto items = page.Session->Items();
            if (!conversation.Elsewhere) Settle(items, State::Stopped);
            SendItems(conversation, L"reset", items, { { L"before", page.From ? L"t:" + std::to_wstring(page.From) : L"" } });
            if (conversation.Is.Ran) return;
            conversation.Followed = page.To;
            conversation.Reader = std::move(page.Session);
            if (conversation.Elsewhere) Tell(conversation);
        });
    }

    void Conversations::SendOlder(Conversation& conversation, std::wstring const& before)
    {
        if (before.size() < 3) return;
        auto at = _wtoi64(before.c_str() + 2);
        if (before[0] == L's')
        {
            Safely([&]
            {
                auto page = m_store->ItemsBefore(conversation.Is.Id, at, PageOf);
                Settle(page.Items, State::Stopped);
                SendItems(conversation, L"older", page.Items, { { L"before", page.Before ? L"s:" + std::to_wstring(page.From) : BeforeStored(conversation) } });
            });
            return;
        }
        ReadPage(conversation, [file = conversation.HistoryFile(), at] { return Transcript::Before(file, at, PageOf); },
                 [this](Conversation& conversation, Transcript::Page& page)
        {
            auto items = page.Session->Items();
            Settle(items, State::Done);
            SendItems(conversation, L"older", items, { { L"before", page.From ? L"t:" + std::to_wstring(page.From) : L"" } });
        });
    }

    void Conversations::SendNewer(Conversation& conversation, std::wstring const& after)
    {
        if (after.size() < 3) return;
        auto at = _wtoi64(after.c_str() + 2);
        if (after[0] == L's')
        {
            KeepItems(conversation, true);
            Safely([&]
            {
                auto page = m_store->ItemsAfter(conversation.Is.Id, at, PageOf);
                if (page.After || !conversation.Process) Settle(page.Items, State::Stopped);
                conversation.AtEnd = !page.After;
                SendItems(conversation, L"newer", page.Items, { { L"after", page.After ? L"s:" + std::to_wstring(page.To) : L"" } });
            });
            return;
        }
        auto end = conversation.Is.Ran ? conversation.Is.HistoryTo : Transcript::SizeOf(conversation.Is.File);
        ReadPage(conversation, [file = conversation.HistoryFile(), at, end]
        {
            Transcript::Page page{ std::make_unique<Reading>([](std::string const&) { return false; }), at, end };
            page.To = Transcript::Read(file, at, end, *page.Session, PageOf);
            page.Session->TakeChanged();
            // The rest is being written.
            if (page.To == at) page.To = end;
            return page;
        }, [this, end](Conversation& conversation, Transcript::Page& page)
        {
            auto items = page.Session->Items();
            bool more = page.To < end;
            Settle(items, State::Done);
            conversation.AtEnd = !more && !conversation.Is.Ran;
            SendItems(conversation, L"newer", items, { { L"after", more ? L"t:" + std::to_wstring(page.To) : conversation.Is.Ran ? L"s:0" : L"" } });
            if (!conversation.AtEnd) return;
            conversation.Followed = page.To;
            conversation.Reader = std::move(page.Session);
        });
    }

    void Conversations::SendSteps(Conversation& conversation, std::wstring const& call)
    {
        auto const& is = conversation.Is;
        if (call.empty() || !conversation.Who().HasFiles) return;
        // Those of one that ran here are kept, and come with the rest.
        if (conversation.Process && std::any_of(conversation.With->Items().begin(), conversation.With->Items().end(), [&](Item const& item) { return item.Id == call; })) return;
        bool kept = false;
        if (is.Ran)
            Safely([&]
            {
                auto number = m_store->NumberOf(is.Id, call);
                if (!number) return;
                auto after = m_store->ItemsAfter(is.Id, number, PageOf).Items;
                kept = std::any_of(after.begin(), after.end(), [&](Item const& item) { return item.Parent == call; });
            });
        if (kept) return;
        auto steps = std::make_shared<Items>();
        ReadPage(conversation, [files = std::vector{ is.File, is.History }, call, steps]
        {
            for (auto const& file : files)
                if (steps->empty()) *steps = Transcript::Steps(file, call);
            return Transcript::Page{};
        }, [this, call, steps](Conversation& conversation, Transcript::Page&)
        {
            if (steps->empty()) return;
            if (!conversation.Elsewhere) Settle(*steps, State::Stopped);
            SendItems(conversation, nullptr, *steps, { { L"under", call } });
        });
    }

    void Conversations::SendAround(Conversation& conversation, std::wstring const& place)
    {
        constexpr int Above = 20;
        auto const& is = conversation.Is;
        if (place[0] != L'@')
        {
            KeepItems(conversation, true);
            auto number = m_store->NumberOf(is.Id, place);
            if (!number) return SendTail(conversation);
            auto page = m_store->ItemsBefore(is.Id, number, Above);
            auto rest = m_store->ItemsAfter(is.Id, number - 1, PageOf);
            page.Items.insert(page.Items.end(), rest.Items.begin(), rest.Items.end());
            if (rest.After || !conversation.Process) Settle(page.Items, State::Stopped);
            conversation.AtEnd = !rest.After;
            SendItems(conversation, L"reset", page.Items, { { L"at", place },
                { L"before", page.Before ? L"s:" + std::to_wstring(page.From) : BeforeStored(conversation) },
                { L"after", rest.After ? L"s:" + std::to_wstring(rest.To) : L"" } });
            return;
        }
        auto at = _wtoi64(place.c_str() + 1);
        auto end = is.Ran ? is.HistoryTo : Transcript::SizeOf(is.File);
        if (at >= end) return SendTail(conversation);
        auto first = std::make_shared<std::wstring>();
        ReadPage(conversation, [file = conversation.HistoryFile(), at, end, first]
        {
            auto page = Transcript::Before(file, at, Above);
            auto above = page.Session->Items().size();
            page.To = Transcript::Read(file, at, end, *page.Session, PageOf);
            page.Session->TakeChanged();
            auto const& items = page.Session->Items();
            for (auto i = above; i < items.size() && first->empty(); ++i)
                if (items[i].Kind == Kind::User || items[i].Kind == Kind::Answer || items[i].Kind == Kind::Activity) *first = items[i].Id;
            return page;
        }, [this, end, first](Conversation& conversation, Transcript::Page& page)
        {
            auto items = page.Session->Items();
            bool more = page.To < end;
            Settle(items, State::Done);
            conversation.AtEnd = !more && !conversation.Is.Ran;
            SendItems(conversation, L"reset", items, { { L"at", *first }, { L"before", page.From ? L"t:" + std::to_wstring(page.From) : L"" },
                { L"after", more ? L"t:" + std::to_wstring(page.To) : conversation.Is.Ran ? L"s:0" : L"" } });
            if (!conversation.AtEnd) return;
            conversation.Followed = page.To;
            conversation.Reader = std::move(page.Session);
        });
    }

    void Conversations::Search(Value const& message)
    {
        constexpr size_t Most = 24;
        auto query = Core::Store::Query::Parse(TextOf(message, L"text"));
        auto results = Value::MakeArray();
        auto fits = [&](Conversation const& each)
        {
            if (each.Empty() || (each.Terminal.empty() ? each.Is.Hidden : m_terminals->IsHidden(each.Terminal)) || each.Lost() || IsHidden(each.Is.Project)) return false;
            if (query.Waiting && !(each.With && each.With->Waiting())) return false;
            if (query.Working && !(each.With && each.With->Working())) return false;
            if (!query.Agent.empty() && !Holds(each.Who().Names.Agent, query.Agent)) return false;
            if (!query.Project.empty())
            {
                auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& p) { return p.Id == each.Is.Project; });
                if (project == m_projects.end() || !Holds(Strings::Project(project->Folder), query.Project)) return false;
            }
            return true;
        };
        std::set<std::wstring> seen;
        auto add = [&](std::wstring const& id, std::wstring const& text, std::wstring const& place)
        {
            if (results.Items().size() >= Most || !seen.insert(id).second) return;
            auto result = Value::MakeObject();
            result.Set(L"id", id);
            result.Set(L"text", text);
            result.Set(L"place", place);
            results.Append(result);
        };
        // What was said under a terminal is found as the terminal, where it is shown.
        auto shown = [](Conversation const& each) { return each.Terminal.empty() ? each.Is.Id : each.Terminal; };
        if (!query.Empty())
        {
            // The terminals, by name or by what they show.
            if (query.Files.empty() && query.Agent.empty() && !query.Waiting)
            {
                size_t some = 0;
                for (auto const& hit : m_terminals->Search(query.Words))
                {
                    if (IsHidden(hit.Project) || (query.Working && !hit.Busy) || (query.Before && hit.Used >= query.Before) || (query.After && hit.Used < query.After)) continue;
                    if (!query.Project.empty())
                    {
                        auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& p) { return p.Id == hit.Project; });
                        if (project == m_projects.end() || !Holds(Strings::Project(project->Folder), query.Project)) continue;
                    }
                    if (++some > 6) break;
                    add(hit.Id, hit.Line, {});
                }
            }
            // By title, or by the conditions alone, the latest first.
            std::vector<Conversation*> all;
            for (auto& each : m_all) all.push_back(each.get());
            std::stable_sort(all.begin(), all.end(), [](auto a, auto b) { return a->Is.Used > b->Is.Used; });
            if (query.Files.empty())
                for (auto each : all)
                    if (fits(*each) && std::all_of(query.Words.begin(), query.Words.end(), [&](auto const& word) { return Holds(each->Is.Title, word); }) &&
                        (!query.Before || each->Is.Used < query.Before) && (!query.After || each->Is.Used >= query.After) && seen.size() < (query.Words.empty() ? Most : 6))
                        add(shown(*each), {}, {});
            for (auto const& match : m_store->Search(query, 200))
                if (auto conversation = Find(match.Conversation); conversation && fits(*conversation)) add(shown(*conversation), match.Text, match.Place);
        }
        auto found = Link::Make(Link::Type::Found);
        if (auto number = message.Find(L"number")) found.Set(L"number", *number);
        found.Set(L"results", results);
        m_send(found);
    }

    // ------------------------------------------------------ what is kept

    void Conversations::Keep(Conversation& conversation)
    {
        // What has not begun is not worth keeping.
        if (!conversation.Empty()) Safely([&] { m_store->Put(conversation.Is); });
    }

    void Conversations::KeepItems(Conversation& conversation, bool all)
    {
        if (conversation.Unkept.empty() || conversation.Empty() || !conversation.With) return;
        bool now = all || GetTickCount64() - conversation.Kept >= KeepEvery;
        Safely([&]
        {
            m_store->Together([&]
            {
                std::set<std::wstring> later;
                // In their order: that is how they are numbered.
                auto const& items = conversation.With->Items();
                auto from = items.size();
                for (size_t left = conversation.Unkept.size(); from > 0 && left > 0;)
                    if (conversation.Unkept.contains(items[--from].Id)) --left;
                for (auto i = from; i < items.size(); ++i)
                {
                    auto const& item = items[i];
                    if (!conversation.Unkept.contains(item.Id)) continue;
                    if (item.Removed) m_store->RemoveItem(conversation.Is.Id, item.Id);
                    else if (item.State == State::Running)
                    {
                        // The first time at once, since that gives it its place.
                        if (!conversation.Unfinished.insert(item.Id).second && !now) later.insert(item.Id);
                        else m_store->PutItem(conversation.Is.Id, item);
                    }
                    else
                    {
                        conversation.Unfinished.erase(item.Id);
                        m_store->PutItem(conversation.Is.Id, item);
                    }
                }
                conversation.Unkept = std::move(later);
            });
        });
        if (now) conversation.Kept = GetTickCount64();
    }

    void Conversations::Follow(Conversation& conversation)
    {
        auto& is = conversation.Is;
        if (conversation.Process || is.File.empty()) return;
        auto& from = is.Ran ? is.ReadTo : conversation.Followed;
        auto size = Transcript::SizeOf(is.File);
        if (from >= size || (!is.Ran && !conversation.Reader)) return;
        if (!conversation.Reader) conversation.Reader = std::make_unique<Reading>([](std::string const&) { return false; });
        auto to = from;
        for (auto most = AtOnce; to == from; most *= 4)
        {
            to = Transcript::Read(is.File, from, (std::min)(size, from + most), *conversation.Reader);
            if (from + most >= size) break;
        }
        if (to == from) return;
        from = to;
        auto changed = conversation.Reader->TakeChanged();
        if (is.Ran)
            Safely([&]
            {
                // The end of what ran here can be there already, when Agentur
                // was cut off.
                auto last = m_store->ItemsBefore(is.Id, 0, 20);
                std::erase_if(changed, [&](Item const& item)
                {
                    return item.Kind == Kind::User && std::any_of(last.Items.begin(), last.Items.end(), [&](Item const& each)
                    {
                        return each.Kind == Kind::User && each.Id != item.Id && each.Text == item.Text && std::abs(each.Started - item.Started) < 10'000;
                    });
                });
                m_store->Together([&]
                {
                    for (auto const& item : changed)
                        if (!item.Removed) m_store->PutItem(is.Id, item);
                    m_store->Put(is);
                });
            });
        if (conversation.Shown && conversation.AtEnd && !changed.empty()) SendItems(conversation, nullptr, changed);
        if (conversation.Elsewhere) Tell(conversation);
    }

    void Conversations::Peek(Conversation& conversation)
    {
        auto const& is = conversation.Is;
        if (conversation.Reader || is.Ran) return Follow(conversation);
        if (is.File.empty() || conversation.Process || conversation.Peeked == conversation.Asked) return;
        conversation.Peeked = conversation.Asked;
        ReadPage(conversation, [file = is.File] { return Transcript::Before(file, Transcript::SizeOf(file), 1); }, [this](Conversation& conversation, Transcript::Page& page)
        {
            if (conversation.Reader || conversation.Is.Ran || conversation.Process) return;
            conversation.Followed = page.To;
            conversation.Reader = std::move(page.Session);
            Tell(conversation);
        });
    }

    void Conversations::OnLooked(Library::Seen const& seen)
    {
        std::vector<Conversation*> changed;
        bool projects = seen.Checked && m_gone != seen.Gone;
        if (seen.Checked) m_gone = seen.Gone;
        Safely([&]
        {
            m_store->Together([&]
            {
                for (auto const& file : seen.Changed)
                {
                    auto session = Stem(file.Path);
                    auto conversation = FindSession(session);
                    if (!conversation)
                    {
                        if (!file.About || m_deleted.contains(session)) continue;
                        m_all.push_back(std::make_unique<Conversation>());
                        conversation = m_all.back().get();
                        auto& is = conversation->Is;
                        is.Id = NewId();
                        is.SessionId = session;
                        is.Folder = file.About->Folder;
                        is.Project = ProjectFor(is.Folder, projects);
                        is.Created = file.About->Time;
                        conversation->Elsewhere = m_running.contains(session);
                        if (conversation->Elsewhere) m_rounds.Start();
                    }
                    auto& is = conversation->Is;
                    bool first = std::exchange(is.File, file.Path) != file.Path;
                    is.FileSize = file.Size;
                    is.FileTime = file.Time;
                    if (conversation->Process || (first && is.Ran)) is.ReadTo = file.Size;
                    if (file.About)
                    {
                        if (!is.Renamed && (file.About->Titled || !is.Ran)) is.Title = file.About->Title;
                        if (!is.Ran && is.Title.empty()) is.Title = Strings::Get(L"Untitled");
                        if (!conversation->Process)
                        {
                            is.Used = (std::max)(is.Used, file.About->Time);
                            if (file.About->Context.Used > 0) is.Context = Core::Json::WriteCompact(file.About->Context.ToJson());
                        }
                    }
                    if (!conversation->Empty()) m_store->Put(is);
                    changed.push_back(conversation);
                }
                for (auto& each : m_all)
                    if (!each->Is.Ran && each->Who().HasFiles && !each->Is.File.empty() && !seen.All.contains(each->Is.File))
                    {
                        each->Is.File.clear();
                        m_store->Put(each->Is);
                        changed.push_back(each.get());
                    }
            });
        });
        if (projects) TellProjects();
        for (auto conversation : changed) Tell(*conversation);
        for (auto& each : m_all)
            if (each->Shown && !each->Process) Follow(*each);
        IndexAll();
    }

    long long Conversations::ProjectFor(std::wstring const& folder, bool& made)
    {
        auto whole = WholeOf(folder);
        for (auto const& project : m_projects)
            if (Same(project.Folder, whole)) return project.Id;
        made = true;
        m_projects.push_back(m_store->ProjectFor(whole));
        return m_projects.back().Id;
    }

    // --------------------------------------- agents that are asked for theirs

    void Conversations::AskForLists(bool now)
    {
        if (!m_wantsLists) return;
        for (auto const& agent : Agents::All())
        {
            auto const& tool = m_tools[agent.Id];
            if (agent.HasFiles || tool.Path.empty()) continue;
            auto& asked = m_lists[agent.Id];
            if (asked.Process || (asked.Began && GetTickCount64() - asked.Began < (now ? AskEvery / 12 : AskEvery))) continue;
            asked.Began = GetTickCount64();
            auto generation = ++asked.Generation;
            auto post = [this, alive = std::weak_ptr(m_alive), dispatcher = m_dispatcher, id = agent.Id, generation](auto work)
            {
                dispatcher.TryEnqueue([this, alive, id, generation, work = std::move(work)]
                {
                    if (!alive.lock()) return;
                    auto& asked = m_lists[id];
                    if (asked.Process && asked.Generation == generation) work(asked);
                });
            };
            Native::ChildProcess::Options options;
            options.Program = tool.Path;
            asked.List = std::make_unique<Agents::Acp::Listing>([raw = &asked](std::string const& line) { return raw->Process && raw->Process->Write(line); });
            auto launch = agent.Start(*agent.Make([](std::string const&) { return false; }), {});
            options.Arguments = m_recording.empty() ? std::move(launch.Arguments) : std::vector{ m_recording };
            options.Environment = std::move(launch.Environment);
            // It works in no folder of the user's.
            options.Folder = Core::AppSettings::DefaultDirectory();
            options.Line = [this, post, id = agent.Id](std::string_view line)
            {
                post([this, id, line = std::string(line)](Asked& asked)
                {
                    asked.List->Receive(line);
                    if (!asked.List->Done()) return;
                    asked.Process.reset();
                    auto list = std::move(asked.List);
                    OnListed(Agents::Of(id), *list);
                });
            };
            options.Closed = [post, id = agent.Id]
            {
                post([id](Asked& asked)
                {
                    Trace::Log(id + L": ended without a list");
                    asked.Process.reset();
                });
            };
            asked.Process = std::make_unique<Native::ChildProcess>(std::move(options));
            if (!asked.Process->Started())
            {
                asked.Process.reset();
                continue;
            }
            m_rounds.Start();
            asked.List->Start();
        }
    }

    void Conversations::OnListed(Agent const& agent, Agents::Acp::Listing const& list)
    {
        Trace::Log(agent.Id + L": has " + std::to_wstring(list.Entries().size()) + L" conversations" + (list.Whole() ? L"" : L", or more"));
        std::vector<Conversation*> changed, stale;
        std::set<std::wstring> folders, sessions;
        bool projects = false;
        Safely([&]
        {
            m_store->Together([&]
            {
                for (auto const& entry : list.Entries())
                {
                    sessions.insert(entry.Id);
                    auto conversation = FindSession(entry.Id);
                    bool fresh = !conversation;
                    if (fresh && m_deleted.contains(entry.Id)) continue;
                    if (fresh)
                    {
                        m_all.push_back(std::make_unique<Conversation>());
                        conversation = m_all.back().get();
                        auto& is = conversation->Is;
                        is.Id = NewId();
                        is.Agent = agent.Id;
                        is.SessionId = entry.Id;
                        is.Folder = entry.Folder;
                        is.Project = ProjectFor(is.Folder, projects);
                        is.Created = entry.Time;
                        conversation->Elsewhere = m_running.contains(entry.Id);
                        folders.insert(WholeOf(is.Folder));
                    }
                    auto& is = conversation->Is;
                    auto before = is;
                    // One that does not say when is not older than it was.
                    is.FileTime = (std::max)(1LL, static_cast<long long>(entry.Time));
                    if (auto title = TitleFrom(entry.Title); !is.Renamed && !title.empty()) is.Title = title;
                    if (is.Title.empty()) is.Title = Strings::Get(L"Untitled");
                    if (!conversation->Process) is.Used = (std::max)(is.Used, entry.Time);
                    // Something was said elsewhere, which this process does not know.
                    else if (conversation->Covered && !conversation->Busy() && is.FileTime > is.ReadTo) stale.push_back(conversation);
                    if (!fresh && is == before) continue;
                    m_store->Put(is);
                    changed.push_back(conversation);
                }
                if (!list.Whole()) return;
                for (auto& each : m_all)
                    if (each->Is.Agent == agent.Id && each->Is.FileTime && !sessions.contains(each->Is.SessionId))
                    {
                        each->Is.FileTime = 0;
                        m_store->Put(each->Is);
                        changed.push_back(each.get());
                    }
            });
        });
        for (auto conversation : stale)
        {
            conversation->Covered = false;
            EndProcess(*conversation);
        }
        if (!folders.empty()) m_library->Watch(std::move(folders));
        if (projects) TellProjects();
        for (auto conversation : changed)
        {
            Tell(*conversation);
            CountReplies(*conversation);
        }
        for (auto& each : m_all)
            if (each->Shown) LookInto(*each);
    }

    void Conversations::LookInto(Conversation& conversation)
    {
        auto const& is = conversation.Is;
        // Another program has written in it since it was told.
        if (conversation.OnlyLooking && conversation.Covered && conversation.Process && !conversation.Busy() &&
            conversation.Who().Changed(is.SessionId) > static_cast<double>(is.ReadTo))
        {
            conversation.Covered = false;
            EndProcess(conversation);
        }
        if (conversation.Who().HasFiles || conversation.Empty() || conversation.Process || conversation.Elsewhere) return;
        if (is.SessionId.empty() || (std::max)(static_cast<double>(is.FileTime), conversation.Who().Changed(is.SessionId)) <= static_cast<double>(is.ReadTo) || m_gone.contains(is.Folder) || ToolOf(conversation).Path.empty()) return;
        Begin(conversation);
        conversation.OnlyLooking = true;
        EnsureProcess(conversation);
        if (!conversation.Process)
        {
            conversation.OnlyLooking = false;
            conversation.Covered = true;
            Cover(conversation);
        }
        Tell(conversation);
    }

    void Conversations::OnRunning(std::map<std::wstring, unsigned long> const& running)
    {
        // What was said in one meanwhile is in the list when it is closed.
        bool closed = std::any_of(m_running.begin(), m_running.end(), [&](auto const& each) { return !running.contains(each.first); });
        m_running = running;
        for (auto& conversation : m_all)
        {
            auto found = running.find(conversation->Is.SessionId);
            bool elsewhere = found != running.end() && !(conversation->Process && conversation->Process->Owns(found->second));
            // The other one has it now, if nothing goes on here.
            if (elsewhere && conversation->Process && !conversation->Busy())
            {
                EndProcess(*conversation);
                conversation->With.reset();
            }
            bool was = std::exchange(conversation->Elsewhere, elsewhere && !conversation->Process);
            if (conversation->Elsewhere) m_rounds.Start();
            if (conversation->Elsewhere && !was && !conversation->Who().HasFiles)
            {
                // From now on there may be something that is not here.
                conversation->Is.ReadTo = 0;
                Keep(*conversation);
            }
            Tell(*conversation);
            if (was && !conversation->Elsewhere && conversation->Shown) LookInto(*conversation);
        }
        if (closed) AskForLists(true);
    }

    void Conversations::SettingsChanged()
    {
        UpdateTools();
        // The one that is not begun yet is new too.
        auto before = std::exchange(m_chosenModels, m_settings.Models);
        for (auto& each : m_all)
        {
            auto& is = each->Is;
            auto chosen = m_settings.Models.find(is.Agent);
            if (!each->Empty() || chosen == m_settings.Models.end()) continue;
            if (auto was = before.find(is.Agent); was != before.end() && was->second == chosen->second) continue;
            is.Model = chosen->second.Model;
            is.Effort = chosen->second.Effort;
            if (auto session = each->With.get())
            {
                if (session->Model() != is.Model) session->SetModel(is.Model);
                if (session->Effort() != is.Effort) session->SetEffort(is.Effort);
            }
            Tell(*each);
        }
        auto modesBefore = std::exchange(m_chosenModes, m_settings.Modes);
        for (auto& each : m_all)
        {
            auto& is = each->Is;
            if (!each->Empty()) continue;
            auto newOf = [&](auto const& modes) { auto found = modes.find(is.Agent); return found == modes.end() ? std::wstring{} : found->second.New; };
            auto mode = newOf(m_settings.Modes);
            if (mode == newOf(modesBefore)) continue;
            // Taken away: the agent's own default.
            if (mode.empty()) mode = L"default";
            if (auto session = each->With.get(); session && session->Mode() != mode) session->SetMode(mode);
            Tell(*each);
        }
        // There may be more places now.
        Later();
    }

    void Conversations::NobodyLooks()
    {
        OnShow({});
        for (auto const& each : m_all) each->Seen = false;
        m_resources->Watch(false);
        m_terminals->NobodyLooks();
    }

    // -------------------------------------------------- for the taskbar

    std::wstring Conversations::ProjectName(Record const& record) const
    {
        for (auto const& each : m_projects)
            if (each.Id == record.Project) return Strings::Project(each.Folder);
        return Strings::Project(record.Folder);
    }

    std::vector<Core::Ui::Entry> Conversations::Entries() const
    {
        using Entry = Core::Ui::Entry;
        /// More that are done than this say nothing any more.
        constexpr size_t MostFinished = 8;
        std::vector<Entry> all;
        for (auto const& each : m_all)
        {
            auto const& is = each->Is;
            auto session = each->With.get();
            bool unread = is.Unread || each->Missed;
            bool goes = session && (session->Working() || session->Waiting() || session->HasWork());
            if (each->Empty() || each->OnlyLooking || (!goes && (!unread || (is.Hidden && each->Terminal.empty())))) continue;
            Entry entry;
            entry.Id = is.Id;
            entry.Title = is.Title;
            entry.Project = ProjectName(is);
            entry.Seen = each->Seen;
            entry.Unread = unread;
            entry.Failed = is.Failed;
            entry.Since = session && session->Working() ? each->Since1970 : is.Used;
            entry.Is = !goes               ? Entry::Kind::Finished
                       : session->Waiting() ? Entry::Kind::Waiting
                       : session->Working() ? Entry::Kind::Working
                                            : Entry::Kind::Background;
            if (entry.Is == Entry::Kind::Waiting)
            {
                auto const& items = session->Items();
                auto open = std::find_if(items.begin(), items.end(), [](Item const& item) { return item.Kind == Kind::Request && item.State == State::Open; });
                if (open != items.end())
                {
                    entry.Asks = Core::Ui::AskedIn(*open, Words(is));
                    if (open->Started > 0) entry.Since = open->Started;
                }
            }
            else if (auto doing = goes ? session->Doing() : nullptr) entry.Doing = TextOf(Core::Chat::Describe(*doing, Words(is)), L"line");
            all.push_back(std::move(entry));
        }
        Core::Ui::Sort(all);
        auto finished = std::find_if(all.begin(), all.end(), [](auto const& each) { return each.Is == Entry::Kind::Finished; });
        if (static_cast<size_t>(all.end() - finished) > MostFinished) all.erase(finished + MostFinished, all.end());
        return all;
    }

    void Conversations::AnswerRequest(std::wstring const& id, std::wstring const& item, bool allow)
    {
        auto conversation = Find(id);
        if (!conversation || !conversation->With) return;
        // Answered on the phone or in the window just now.
        auto const& items = conversation->With->Items();
        if (std::none_of(items.begin(), items.end(), [&](Item const& each) { return each.Id == item && each.State == State::Open; })) return;
        auto answer = Value::MakeObject();
        answer.Set(L"choice", allow ? L"allow" : L"deny");
        auto message = Link::Make(Link::Type::Answer);
        message.Set(L"id", id);
        message.Set(L"item", item);
        message.Set(L"answer", answer);
        Take(Link::Type::Answer, message);
    }

    bool Conversations::AtWork() const
    {
        return std::any_of(m_all.begin(), m_all.end(), [](auto const& each) { return IsWorking(*each) || (each->With && each->With->HasTasks()); });
    }

    std::vector<std::wstring> Conversations::WouldEnd() const
    {
        std::vector<std::wstring> all;
        for (auto const& each : m_all)
        {
            if (!each->Process || each->OnlyLooking || (!each->Busy() && !each->Remote())) continue;
            auto const& session = *each->With;
            std::wstring what;
            auto add = [&](std::wstring const& more) { what += (what.empty() ? L"" : L", ") + more; };
            if (session.Waiting()) add(Strings::Get(L"StateWaiting"));
            else if (session.Working()) add(Strings::Get(L"StateWorking"));
            bool tasks = false;
            for (auto const& item : session.Items())
                if (item.Kind == Kind::Task && item.State == State::Running)
                {
                    add(TextOf(Core::Chat::Describe(item, Words(each->Is)), L"line"));
                    tasks = true;
                }
            if (session.HasWork() && !tasks) add(Strings::Get(L"NoticeLostTime"));
            if (each->Remote()) add(Strings::Get(L"PhoneOn"));
            all.push_back(each->Is.Title + L" \x2013 " + what);
        }
        for (auto& each : m_terminals->WouldEnd()) all.push_back(std::move(each));
        return all;
    }

    void Conversations::CountReplies(Conversation const& conversation)
    {
        auto const& is = conversation.Is;
        auto const& who = conversation.Who();
        if (who.HasFiles || !who.RepliesArguments || is.SessionId.empty() || IsHidden(is.Project) || !m_recording.empty()) return;
        auto tool = m_tools.find(who.Id);
        if (tool == m_tools.end() || tool->second.Path.empty()) return;
        // When something was last said in it.
        auto to = (std::max)(is.FileTime, static_cast<long long>(is.Used));
        auto key = who.Id + L":" + is.SessionId;
        if (auto counted = m_counted.find(key); counted != m_counted.end() && counted->second >= to) return;
        m_counted[key] = to;
        m_library->Count(is.Id, key, to, tool->second.Path, who.RepliesArguments(is.SessionId), who.RepliesIn);
    }

    void Conversations::IndexAll()
    {
        for (auto const& each : m_all)
        {
            auto const& is = each->Is;
            if (is.File.empty() || IsHidden(is.Project) || !each->Who().HasFiles) continue;
            auto counted = m_counted.find(is.File);
            if (counted != m_counted.end() && counted->second == is.FileSize) continue;
            m_counted[is.File] = is.FileSize;
            m_library->Count(is.Id, is.File);
        }
        for (auto const& each : m_all) CountReplies(*each);
        std::vector<Conversation*> all;
        for (auto& each : m_all) all.push_back(each.get());
        std::stable_sort(all.begin(), all.end(), [](auto a, auto b) { return a->Is.Used > b->Is.Used; });
        std::vector<Library::ToIndex> files;
        for (auto each : all)
        {
            auto const& is = each->Is;
            // A copy's beginning is in the search as the other one's.
            if (is.File.empty() || (is.Ran && is.History != is.File) || IsHidden(is.Project)) continue;
            files.push_back({ is.Id, is.File, is.Ran ? is.HistoryTo : is.FileSize });
        }
        m_library->Index(std::move(files));
    }

    // ------------------------------------------------------- from time to time

    void Conversations::Later()
    {
        if (!m_flush.IsRunning()) m_flush.Start();
    }

    void Conversations::Flush()
    {
        for (auto& each : m_all)
        {
            auto& conversation = *each;
            if (!conversation.With) continue;
            auto& session = *conversation.With;
            auto& is = conversation.Is;
            if (auto unread = session.TakeUnread(); !unread.empty())
            {
                // As after a stop: kept until the user sends it.
                for (auto& message : unread)
                {
                    message.Id = L"w" + m_run + std::to_wstring(++m_begun);
                    for (auto& file : message.Files) file.Data.clear();
                }
                conversation.Waits.insert(conversation.Waits.begin(), unread.begin(), unread.end());
                conversation.Held = true;
                KeepWaits(conversation);
            }
            auto changed = session.TakeChanged();
            if (conversation.Shown && conversation.AtEnd && !changed.empty()) SendItems(conversation, nullptr, changed);
            for (auto const& item : changed)
            {
                conversation.Unkept.insert(item.Id);
                if (item.Kind == Kind::Request && item.State == State::Withdrawn && TextOf(item.Output, L"choice") == L"elsewhere")
                    Safely([&] { m_store->Log(is.Id, Core::Time::Now(), item.Name, Core::Json::WriteCompact(item.Input), L"answered on another device"); });
            }
            KeepItems(conversation, false);

            auto before = is;
            is.SessionId = session.Id();
            is.Model = session.Model();
            is.Effort = session.Effort();
            is.Mode = session.Mode();
            if (!is.Renamed && !conversation.Empty())
                if (auto title = TitleFrom(session.Title()); !title.empty()) is.Title = title;
            if (conversation.Process && !conversation.Covered && (session.Ready() || session.Broken()))
            {
                conversation.Covered = true;
                if (!conversation.Who().HasFiles) is.ReadTo = (std::max)(is.FileTime, static_cast<long long>(Core::Time::Now() + Slack));
            }
            bool working = session.Working();
            if (working) is.Failed = false;
            if (working && !conversation.WasWorking)
            {
                conversation.TurnBegan = GetTickCount64();
                conversation.Since1970 = Core::Time::Now();
                conversation.Missed = false;
                if (conversation.Problem == L"memoryLimit") conversation.Problem.clear();
            }
            if (std::exchange(conversation.WasWorking, working) && !working)
            {
                is.Used = Core::Time::Now();
                is.Unread = !conversation.Shown;
                conversation.Missed = !conversation.Seen;
                is.Failed = EndedBadly(session.Items());
                if (!conversation.Terminal.empty() && m_terminals) m_terminals->Say(conversation.Terminal, LastWords(session.Items()), conversation.Who().Names.Agent);
                if (is.Failed) conversation.Held = !conversation.Waits.empty();
                if (is.Failed && m_resources->MemoryRanOut(is.Project, conversation.TurnBegan)) conversation.Problem = L"memoryLimit";
                // After those that have waited longer.
                conversation.Since = is.Used;
                is.Context = Core::Json::WriteCompact(session.Context().ToJson());
                Cover(conversation);
                CountReplies(conversation);
                for (auto const& [model, room] : session.Rooms())
                    if (std::exchange(m_rooms[model], room) != room) Safely([&] { m_store->PutRoom(model, room); });
            }
            if (!(is == before)) Keep(conversation);
            if (conversation.Shown) TellCommands(conversation);
        }
        Go();
        TellOthers();
        for (auto& each : m_all)
            if (each->With || !each->Waits.empty()) Tell(*each);
    }

    void Conversations::LookAround()
    {
        bool anything = false;
        for (auto& [agent, asked] : m_lists)
        {
            if (!asked.Process) continue;
            anything = true;
            if (GetTickCount64() - asked.Began < AnswerWithin) continue;
            Trace::Log(agent + L": gave no list");
            asked.Process.reset();
        }
        for (auto& conversation : m_all)
        {
            if (conversation->Shown)
            {
                anything = true;
                Follow(*conversation);
                LookInto(*conversation);
            }
            else if (conversation->Elsewhere && conversation->Who().HasFiles)
            {
                anything = true;
                Peek(*conversation);
            }
            KeepItems(*conversation, false);
            if (!conversation->Process)
            {
                // Its items are in the store.
                if (conversation->With && !conversation->Shown && conversation->Unkept.empty() && !conversation->Empty() && !ToolOf(*conversation).Looking)
                    conversation->With.reset();
                continue;
            }
            anything = true;
            auto& session = *conversation->With;
            if (session.HasWork() || conversation->Remote())
            {
                // The idle time starts when nothing is left.
                conversation->LastUsed = GetTickCount64();
                if (conversation->Shown) session.AskForOutput();
                continue;
            }
            // A process takes some 300 MB. The next message starts another,
            // which takes the conversation up where it was.
            if (session.Working() || session.Waiting() || !session.Ready() ||
                GetTickCount64() - conversation->LastUsed < static_cast<ULONGLONG>(m_settings.IdleMinutes) * 60'000)
                continue;
            Trace::Log(conversation->Is.Agent + L": idle, ended for " + conversation->Is.Id);
            EndProcess(*conversation);
        }
        // Only an agent's process has the tools to send with.
        if (std::any_of(m_all.begin(), m_all.end(), [](auto const& each) { return each->Process != nullptr; }))
        {
            Safely([&] { PassOn(); });
            m_terminals->Poll();
        }
        if (!anything) m_rounds.Stop();
    }
}
