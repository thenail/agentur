#include "pch.h"
#include "Terminals.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include "Agents/Message.h"
#include "Link.h"
#include "Native/Shell.h"
#include "Programs.h"
#include "Settings.h"
#include "Strings.h"
#include "Times.h"
#include "Trace.h"

namespace Agentur
{
    using Core::Json::TextOf;
    using Core::Json::Value;

    namespace
    {
        /// What it writes goes to the window so soon, so that typing feels
        /// like typing.
        constexpr auto Every = std::chrono::milliseconds(15);
        /// The files for the agents' tools are written less often, and hold so much.
        constexpr ULONGLONG LogEvery = 2000;
        constexpr size_t LoggedLines = 400;
        /// What they have written is saved so often while they write, in case
        /// Agentur is cut off, and always when their shells end.
        constexpr ULONGLONG SaveEvery = 30'000;

        std::wstring Data() { return Core::AppSettings::DefaultDirectory(); }

        /// A name for its file: the id with only what a file name may have.
        std::wstring FileOf(std::wstring const& id)
        {
            std::wstring name;
            for (auto c : id) name.push_back(iswalnum(c) ? c : L'-');
            return Core::Terminal::LogFolder(Data()) + L"\\" + name + L".txt";
        }

        /// The start of the paths of the files its shell and the box talk through.
        std::wstring KeysOf(std::wstring const& id)
        {
            std::wstring name;
            for (auto c : id) name.push_back(iswalnum(c) ? c : L'-');
            return Core::Terminal::KeysPath(Data()) + L"\\" + name;
        }

        /// A file as text, the end of it when it is long.
        std::wstring TextIn(std::wstring const& path, unsigned long long most)
        {
            std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
            if (!file) return {};
            auto size = static_cast<unsigned long long>(file.tellg());
            auto from = size > most ? size - most : 0;
            file.seekg(static_cast<std::streamoff>(from));
            std::string bytes(std::istreambuf_iterator<char>(file), {});
            // Not from the middle of a line.
            if (from) bytes.erase(0, (std::min)(bytes.find('\n'), bytes.size() - 1) + 1);
            if (bytes.starts_with("\xEF\xBB\xBF")) bytes.erase(0, 3);
            return Core::Json::FromUtf8(bytes);
        }

        bool IsFile(std::wstring const& path)
        {
            auto is = GetFileAttributesW(path.c_str());
            return is != INVALID_FILE_ATTRIBUTES && !(is & FILE_ATTRIBUTE_DIRECTORY);
        }

        bool IsFolder(std::wstring const& path)
        {
            auto is = GetFileAttributesW(path.c_str());
            return is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_DIRECTORY);
        }

        /// PowerShell 7 where it is installed, as Windows Terminal and VS Code
        /// take it; else the PowerShell of Windows, and cmd.exe at the last.
        std::pair<std::wstring, std::wstring> Shell()
        {
            wchar_t found[MAX_PATH]{};
            if (SearchPathW(nullptr, L"pwsh.exe", nullptr, MAX_PATH, found, nullptr)) return { found, L"-NoLogo" };
            wchar_t programs[MAX_PATH]{};
            if (GetEnvironmentVariableW(L"ProgramFiles", programs, MAX_PATH))
                if (auto pwsh = std::wstring(programs) + L"\\PowerShell\\7\\pwsh.exe"; IsFile(pwsh)) return { pwsh, L"-NoLogo" };
            wchar_t system[MAX_PATH]{};
            GetSystemDirectoryW(system, MAX_PATH);
            if (auto windows = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe"; IsFile(windows)) return { windows, L"-NoLogo" };
            return { std::wstring(system) + L"\\cmd.exe", L"" };
        }

        /// PowerShell runs Integration after one's profile, as it is given
        /// in its command line, so that it tells where its commands begin and
        /// end; not as a file, which the execution policy might not allow.
        std::wstring WithIntegration(std::wstring const& program, std::wstring const& arguments)
        {
            if (_wcsicmp(std::filesystem::path(program).filename().c_str(), L"cmd.exe") == 0) return arguments;
            auto script = Core::Terminal::Integration();
            auto encoded = Core::Agents::Base64(std::string_view(reinterpret_cast<char const*>(script.data()), script.size() * sizeof(wchar_t)));
            return arguments + L" -NoExit -EncodedCommand " + encoded;
        }

        /// What the window is told of at once: the commands, whether the shell
        /// waits for one, and its folder.
        std::tuple<unsigned long long, bool, bool, std::wstring> RunsOf(Core::Terminal::Screen const& screen)
        {
            auto const& runs = screen.Runs();
            return { runs.empty() ? 0 : runs.back().Number, !runs.empty() && runs.back().Exit.has_value(), screen.Waits(), screen.Folder() };
        }
    }

    Terminals::Terminals(winrt::Windows::System::DispatcherQueue const& dispatcher, Jobs jobs, Stored stored, std::function<void(Value const&)> send)
        : m_dispatcher(dispatcher), m_jobs(std::move(jobs)), m_stored(std::move(stored)), m_send(std::move(send))
    {
        m_stored([this](Core::Store::Store& store)
        {
            for (auto const& record : store.Terminals())
            {
                auto terminal = std::make_unique<Terminal>();
                terminal->Id = record.Id;
                terminal->Project = record.Project;
                terminal->Number = record.Number;
                terminal->Title = record.Title;
                terminal->Renamed = record.Renamed;
                terminal->Asked = record.Asked;
                terminal->At = record.Folder;
                terminal->Created = record.Created;
                terminal->Used = record.Used;
                terminal->Pinned = record.Pinned;
                terminal->Hidden = record.Hidden;
                terminal->Conversation = record.Conversation;
                terminal->Before = terminal->Worked = true;
                terminal->Past = store.Output(record.Id);
                terminal->Screen.Feed(Core::Json::ToUtf8(terminal->Past));
                terminal->Saved = terminal->Logged = terminal->Screen.Changes();
                m_all.push_back(std::move(terminal));
            }
        });
        m_timer = m_dispatcher.CreateTimer();
        m_timer.Interval(Every);
        m_timer.IsRepeating(false);
        m_timer.Tick([this](auto&&, auto&&)
        {
            for (auto const& id : m_watched)
                if (auto watched = Find(id); watched && watched->Kept.Whole() != watched->Sent) SendOutput(*watched, false);
        });
        m_busyTimer = m_dispatcher.CreateTimer();
        m_busyTimer.Interval(std::chrono::seconds(1));
        m_busyTimer.Tick([this](auto&&, auto&&)
        {
            LookAtBusy();
            WriteLogs(false);
        });
        // What an Agentur before this one left is no longer true.
        std::error_code none;
        std::filesystem::remove_all(Core::Terminal::LogFolder(Data()), none);
        std::filesystem::remove_all(Core::Terminal::RequestPath(Data()), none);
        std::filesystem::remove(Core::Terminal::StatePath(Data()), none);
        std::filesystem::remove_all(Core::Terminal::KeysPath(Data()), none);
    }

    Terminals::~Terminals()
    {
        m_alive.reset();
        m_timer.Stop();
        m_busyTimer.Stop();
        for (auto& each : m_all) End(*each);
        std::error_code none;
        std::filesystem::remove(Core::Terminal::StatePath(Data()), none);
        std::filesystem::remove_all(Core::Terminal::LogFolder(Data()), none);
        std::filesystem::remove_all(Core::Terminal::KeysPath(Data()), none);
    }

    Terminals::Terminal* Terminals::Find(std::wstring const& id)
    {
        for (auto& each : m_all)
            if (each->Id == id) return each.get();
        return nullptr;
    }

    void Terminals::Projects(std::vector<Core::Store::ProjectRecord> const& projects, std::set<std::wstring> const& gone)
    {
        m_projects = projects;
        bool changed = false;
        std::erase_if(m_all, [&](auto const& each)
        {
            auto project = std::find_if(projects.begin(), projects.end(), [&](auto const& one) { return one.Id == each->Project; });
            if (project != projects.end()) each->Folder = project->Folder;
            if (!each->Console || (project != projects.end() && !project->Hidden && !gone.contains(project->Folder))) return false;
            Trace::Log(L"terminals: " + each->Id + L" ended, its project is gone");
            changed = true;
            return !End(*each);
        });
        if (changed) TellAll();
    }

    Value Terminals::Status(Terminal const& terminal) const
    {
        auto status = Value::MakeObject();
        status.Set(L"id", terminal.Id);
        status.Set(L"project", static_cast<double>(terminal.Project));
        status.Set(L"name", ShownAs(terminal));
        status.Set(L"title", ShownAs(terminal));
        status.Set(L"called", NameOf(terminal));
        status.Set(L"failed", terminal.Failed);
        status.Set(L"busy", terminal.Busy);
        status.Set(L"open", terminal.Console != nullptr);
        status.Set(L"used", terminal.Used);
        status.Set(L"pinned", terminal.Pinned);
        status.Set(L"hidden", terminal.Hidden);
        status.Set(L"waits", terminal.Console && terminal.Screen.Waits());
        status.Set(L"folder", terminal.Console ? terminal.Screen.Folder() : std::wstring());
        // The last command, once it has ended, as its shell told (Integration).
        auto const& runs = terminal.Screen.Runs();
        if (!runs.empty() && runs.back().Exit)
        {
            auto const& run = runs.back();
            auto last = Value::MakeObject();
            last.Set(L"number", static_cast<double>(run.Number));
            last.Set(L"command", run.Command);
            last.Set(L"folder", run.Folder);
            last.Set(L"exit", static_cast<double>(*run.Exit));
            last.Set(L"output", run.Output);
            status.Set(L"last", last);
        }
        return status;
    }

    void Terminals::TellAll(std::wstring const& opened)
    {
        auto all = Value::MakeArray();
        for (auto const& each : m_all) all.Append(Status(*each));
        auto message = Link::Make(Link::Type::TerminalList);
        message.Set(L"terminals", all);
        if (!opened.empty()) message.Set(L"opened", opened);
        m_send(message);
        WriteState();
    }

    std::wstring Terminals::NameOf(Terminal const& terminal) const { return Strings::Format(L"TerminalName", { std::to_wstring(terminal.Number) }); }

    std::wstring Terminals::ShownAs(Terminal const& terminal) const
    {
        if (terminal.Title.empty()) return NameOf(terminal);
        if (terminal.Renamed) return terminal.Title;
        // Of two that are called the same, the later has its number.
        bool again = std::any_of(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Project == terminal.Project && each->Number < terminal.Number && each->Title == terminal.Title; });
        return again ? terminal.Title + L" (" + std::to_wstring(terminal.Number) + L")" : terminal.Title;
    }

    bool Terminals::Entitle(Terminal& terminal, bool ended)
    {
        auto const& runs = terminal.Screen.Runs();
        // Looked for in what it writes until it has told one.
        if (auto number = runs.empty() || runs.back().Exit ? 0 : runs.back().Number; number != terminal.AddressOf || terminal.Address.empty())
        {
            terminal.AddressOf = number;
            terminal.Address = number ? Core::Terminal::Address(terminal.Screen.Writes()) : std::wstring();
        }
        if (ended) terminal.Address.clear();
        if (terminal.Renamed) return false;
        auto title = Core::Terminal::TitleOf(runs, terminal.Address, terminal.Before ? std::wstring() : terminal.Asked);
        // What was done in it before still names it.
        if (terminal.Before && title.empty()) return false;
        terminal.Before = false;
        return std::exchange(terminal.Title, title) != title;
    }

    void Terminals::NobodyLooks() { m_watched.clear(); }

    bool Terminals::Take(std::wstring const& type, Value const& message)
    {
        using namespace Link::Type;
        if (type == NewTerminal)
        {
            auto project = message.Find(L"project");
            auto opened = Open(project ? static_cast<long long>(project->AsNumber().value_or(0)) : 0);
            // Typed once its shell is there.
            if (opened) opened->Command = Core::Json::ToUtf8(TextOf(message, L"text"));
            if (opened && !opened->Command.empty()) Touch(*opened);
            return true;
        }
        if (type != CloseTerminal && type != WatchTerminal && type != TerminalInput && type != TerminalSize && type != TerminalRun && type != TerminalComplete && type != TerminalPast) return false;
        auto id = TextOf(message, L"id");
        if (type == CloseTerminal) Close(id);
        else if (type == WatchTerminal)
        {
            if (!Core::Json::IsSet(message, L"on"))
            {
                m_watched.erase(id);
                return true;
            }
            auto terminal = Find(id);
            if (!terminal) return true;
            m_watched.insert(id);
            // One from before gets a shell when it is looked at, once its size
            // is known: at another, the console would draw over what it wrote.
            if (!terminal->Console && terminal->Sized) Start(*terminal);
            else SendOutput(*terminal, true);
        }
        else if (auto terminal = Find(id); terminal && !terminal->Console && type == TerminalRun)
        {
            // Typed once its shell is there.
            Start(*terminal);
            if (terminal->Console) terminal->Command = Core::Json::ToUtf8(TextOf(message, L"text"));
            Touch(*terminal);
        }
        else if (terminal && (terminal->Console || type == TerminalSize))
        {
            if (type == TerminalInput)
            {
                auto typed = Core::Json::ToUtf8(TextOf(message, L"data"));
                terminal->Console->Write(typed);
                // A shell that does not tell of its commands.
                if (!terminal->Screen.Integrated() && !Core::Terminal::IsAnswer(typed)) Touch(*terminal);
            }
            else if (type == TerminalRun)
            {
                Run(*terminal, TextOf(message, L"text"));
                Touch(*terminal);
            }
            else if (type == TerminalComplete) Complete(*terminal, message);
            else if (type == TerminalPast) SendPast(*terminal);
            else
            {
                auto number = [&](wchar_t const* name, short least)
                {
                    auto found = message.Find(name);
                    return static_cast<short>(std::clamp(found ? found->AsNumber().value_or(0) : 0.0, static_cast<double>(least), 1000.0));
                };
                auto columns = number(L"columns", 10), rows = number(L"rows", 3);
                terminal->Sized = true;
                if (columns != terminal->Columns || rows != terminal->Rows)
                {
                    terminal->Columns = columns;
                    terminal->Rows = rows;
                    if (terminal->Console)
                    {
                        terminal->Console->Resize(columns, rows);
                        terminal->Kept.Size(columns, rows);
                        // The window takes the size from here, in its place in what is written.
                        if (m_watched.contains(id)) SendOutput(*terminal, false);
                    }
                    terminal->Screen.Resize(rows, columns);
                }
                if (!terminal->Console && !terminal->Failed && m_watched.contains(id)) Start(*terminal);
            }
        }
        return true;
    }

    Terminals::Terminal* Terminals::Open(long long id, bool show)
    {
        auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return each.Id == id && !each.Hidden; });
        if (project == m_projects.end()) return nullptr;
        int number = 1;
        int there = 0;
        for (auto const& each : m_all)
            if (each->Project == id && each->Console) ++there;
        if (there >= Core::Terminal::Most) return nullptr;
        // The lowest number not taken in the project.
        while (std::any_of(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Project == id && each->Number == number; })) ++number;

        auto terminal = std::make_unique<Terminal>();
        terminal->Id = Core::Terminal::IdOf(id, number);
        terminal->Project = id;
        terminal->Number = number;
        terminal->Folder = terminal->At = project->Folder;
        terminal->Created = terminal->Used = Core::Time::Now();
        auto opened = terminal->Id;
        auto made = terminal.get();
        m_all.push_back(std::move(terminal));
        Start(*made);
        TellAll(show ? opened : std::wstring());
        return made;
    }

    void Terminals::Start(Terminal& started)
    {
        auto terminal = &started;
        auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return each.Id == terminal->Project && !each.Hidden; });
        if (project == m_projects.end() || terminal->Console) return;
        // The project's folder is gone: what was written can be read all the same.
        if (terminal->Before && !IsFolder(project->Folder)) return SendOutput(*terminal, true);
        auto open = std::count_if(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Project == terminal->Project && each->Console; });
        if (open >= Core::Terminal::Most) return SendOutput(*terminal, true);
        terminal->Folder = project->Folder;
        terminal->Failed = false;
        terminal->Kept = {};
        terminal->Kept.Size(terminal->Columns, terminal->Rows);
        terminal->Sent = 0;
        terminal->Screen = Core::Terminal::Screen(terminal->Rows, terminal->Columns);

        auto [program, arguments] = Shell();
        Native::PseudoConsole::Options options;
        options.Program = program;
        options.Arguments = WithIntegration(program, arguments);
        options.Folder = IsFolder(terminal->At) ? terminal->At : IsFolder(project->Folder) ? project->Folder : std::wstring();
        {
            std::error_code none;
            std::filesystem::create_directories(Core::Terminal::KeysPath(Data()), none);
            // One with this number may have been here before.
            for (auto ending : { L".ask", L".done", L".line", L".shell", L".say", L".said", L".past" }) std::filesystem::remove(KeysOf(terminal->Id) + ending, none);
        }
        // The console begins empty. The shell writes in it what was there before,
        // so that the console knows of it and it stands over the prompt.
        terminal->Above = !terminal->Past.empty();
        terminal->Handed = terminal->Above && _wcsicmp(std::filesystem::path(program).filename().c_str(), L"cmd.exe") != 0 &&
                           Core::Terminal::PutFile(KeysOf(terminal->Id) + L".past", Core::Json::ToUtf8(terminal->Past));
        terminal->Taken = false;
        terminal->Held = terminal->Handed ? GetTickCount64() : 0;
        options.Environment = { { L"TERM_PROGRAM", L"Agentur" }, { L"COLORTERM", L"truecolor" }, { L"AGENTUR_TERMINAL", KeysOf(terminal->Id) } };
        options.Within = m_jobs(*project);
        options.Columns = terminal->Columns;
        options.Rows = terminal->Rows;
        auto alive = std::weak_ptr(m_alive);
        auto dispatcher = m_dispatcher;
        auto key = terminal->Id;
        auto shell = terminal->Shell = ++m_shells;
        options.Output = [this, alive, dispatcher, key, shell](std::string_view bytes)
        {
            dispatcher.TryEnqueue([this, alive, key, shell, bytes = std::string(bytes)]
            {
                if (!alive.lock()) return;
                auto terminal = Find(key);
                if (!terminal || terminal->Shell != shell || !terminal->Console) return;
                terminal->Kept.Feed(bytes);
                auto before = RunsOf(terminal->Screen);
                auto answers = terminal->Screen.Answers();
                terminal->Screen.Feed(bytes);
                if (terminal->Screen.Answers() != answers) SendCompleted(*terminal);
                // A command has begun or ended: the window shows the one that failed.
                if (RunsOf(terminal->Screen) != before)
                {
                    if (!terminal->Screen.Folder().empty()) terminal->At = terminal->Screen.Folder();
                    Entitle(*terminal);
                    // A command, and not only that the shell is there.
                    if (!terminal->Screen.Runs().empty()) Touch(*terminal);
                    TellAll();
                }
                // The shell is there: what an agent asked for is typed now.
                if (!terminal->Command.empty() && terminal->Console) terminal->Console->Write(std::exchange(terminal->Command, {}) + "\r");
                if (!terminal->Said.empty()) PutSaid(*terminal);
                // The shell writes it now: not seen twice, if the window has it already,
                // but all at once when the prompt is there.
                if (terminal->Handed && !IsFile(KeysOf(key) + L".past"))
                {
                    terminal->Handed = false;
                    terminal->Taken = true;
                    terminal->Held = GetTickCount64();
                }
                if (terminal->Above && !IsFile(KeysOf(key) + L".past") && terminal->Screen.Integrated())
                {
                    terminal->Above = terminal->Taken = false;
                    terminal->Held = 0;
                    if (m_watched.contains(key)) SendOutput(*terminal, true);
                }
                if (m_watched.contains(key)) Soon();
            });
        };
        options.Closed = [this, alive, dispatcher, key, shell]
        {
            dispatcher.TryEnqueue([this, alive, key, shell]
            {
                if (!alive.lock()) return;
                // Its shell has ended, as with exit.
                if (auto terminal = Find(key); terminal && terminal->Console && terminal->Shell == shell)
                {
                    Trace::Log(L"terminals: " + key + L" ended by itself");
                    Close(key);
                }
            });
        };
        terminal->Console = std::make_unique<Native::PseudoConsole>(std::move(options));
        if (!terminal->Console->Started())
        {
            Trace::Log(L"terminals: " + terminal->Id + L" could not start, " + std::to_wstring(terminal->Console->Error()));
            terminal->Console.reset();
            terminal->Held = 0;
            terminal->Failed = true;
            terminal->Kept.Feed("\x1b[31m" + Core::Json::ToUtf8(Strings::Format(L"TerminalNoStart", { std::filesystem::path(program).filename().wstring() })) + "\x1b[0m\r\n");
        }
        else Trace::Log(L"terminals: " + terminal->Id + L" started");
        if (!m_busyTimer.IsRunning()) m_busyTimer.Start();
        if (m_watched.contains(terminal->Id)) SendOutput(*terminal, true);
        TellAll();
    }

    void Terminals::Close(std::wstring const& id)
    {
        auto found = std::find_if(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Id == id; });
        if (found == m_all.end()) return;
        Trace::Log(L"terminals: " + id + L" closed");
        if (!End(**found)) m_all.erase(found);
        m_watched.erase(id);
        TellAll();
    }

    bool Terminals::End(Terminal& terminal)
    {
        // With all that it started. Not in Find's way: what it still writes is dropped.
        bool ran = terminal.Console != nullptr;
        Entitle(terminal, true);
        terminal.Console.reset();
        terminal.Busy = terminal.Failed = false;
        terminal.Said.clear();
        terminal.Command.clear();
        // Nothing was done in it: as a conversation in which nothing was said.
        if (!terminal.Worked && !terminal.Renamed && !terminal.Pinned) return false;
        if (!ran) return true;
        terminal.Before = true;
        terminal.Past = Painted(terminal);
        terminal.Above = terminal.Handed = terminal.Taken = false;
        terminal.Held = 0;
        Keep(terminal);
        m_stored([&](Core::Store::Store& store) { store.PutOutput(terminal.Id, terminal.Past); });
        terminal.Kept = {};
        terminal.Sent = 0;
        terminal.Screen = Core::Terminal::Screen(terminal.Rows, terminal.Columns);
        terminal.Screen.Feed(Core::Json::ToUtf8(terminal.Past));
        terminal.Saved = terminal.Logged = terminal.Screen.Changes();
        return true;
    }

    std::wstring Terminals::Painted(Terminal const& terminal) const
    {
        auto text = terminal.Taken ? terminal.Past : (terminal.Above ? terminal.Past : std::wstring()) + terminal.Screen.Painted();
        // The latest of it, from the start of a line.
        constexpr size_t most = 512 * 1024;
        if (text.size() > most) text.erase(0, (std::min)(text.find(L'\n', text.size() - most), text.size() - 1) + 1);
        return text;
    }

    void Terminals::Touch(Terminal& terminal)
    {
        terminal.Used = Core::Time::Now();
        terminal.Worked = true;
        terminal.Hidden = false;
        Keep(terminal);
    }

    Core::Store::TerminalRecord Terminals::RecordOf(Terminal const& t) const
    {
        return { t.Id, t.Project, t.Number, t.Title, t.Renamed, t.Asked, t.At, t.Created, t.Used, t.Pinned, t.Hidden, t.Conversation };
    }

    void Terminals::Keep(Terminal& terminal, bool output)
    {
        if (!terminal.Worked && !terminal.Renamed && !terminal.Pinned) return;
        m_stored([&](Core::Store::Store& store)
        {
            store.Put(RecordOf(terminal));
            if (output) store.PutOutput(terminal.Id, Painted(terminal));
        });
        if (output) terminal.Saved = terminal.Screen.Changes();
    }

    std::vector<std::pair<std::wstring, std::wstring>> Terminals::Tied() const
    {
        std::vector<std::pair<std::wstring, std::wstring>> all;
        for (auto const& each : m_all)
            if (!each->Conversation.empty()) all.emplace_back(each->Id, each->Conversation);
        return all;
    }

    void Terminals::Rename(std::wstring const& id, std::wstring const& title)
    {
        auto terminal = Find(id);
        if (!terminal || title.empty()) return;
        terminal->Title = title;
        terminal->Renamed = true;
        Keep(*terminal);
        TellAll();
    }

    void Terminals::Pin(std::wstring const& id, bool on)
    {
        auto terminal = Find(id);
        if (!terminal) return;
        terminal->Pinned = on;
        Keep(*terminal);
        TellAll();
    }

    void Terminals::Hide(std::wstring const& id, bool on)
    {
        auto terminal = Find(id);
        if (!terminal) return;
        terminal->Hidden = on;
        Keep(*terminal);
        if (on && !terminal->Busy) return Close(id);
        TellAll();
    }

    void Terminals::Delete(std::wstring const& id)
    {
        auto found = std::find_if(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Id == id; });
        if (found == m_all.end()) return;
        auto gone = std::move(*found);
        m_all.erase(found);
        gone->Console.reset();
        m_stored([&](Core::Store::Store& store) { store.DeleteTerminal(id); });
        std::error_code none;
        std::filesystem::remove(FileOf(id), none);
        m_watched.erase(id);
        Trace::Log(L"terminals: " + id + L" deleted");
        TellAll();
    }

    std::vector<Terminals::Hit> Terminals::Search(std::vector<std::wstring> const& words) const
    {
        auto find = [](std::wstring const& text, std::wstring const& word) -> std::pair<size_t, size_t>
        {
            int length = 0;
            auto at = FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC, text.c_str(), static_cast<int>(text.size()),
                                      word.c_str(), static_cast<int>(word.size()), &length, nullptr, nullptr, 0);
            return at < 0 ? std::pair(std::wstring::npos, size_t{ 0 }) : std::pair(static_cast<size_t>(at), static_cast<size_t>(length));
        };
        std::vector<Hit> hits;
        for (auto const& each : m_all)
        {
            if (each->Hidden || (!each->Worked && !each->Renamed && !each->Pinned)) continue;
            Hit hit{ each->Id, each->Project, each->Used, each->Busy, {} };
            auto name = ShownAs(*each);
            if (!std::all_of(words.begin(), words.end(), [&](auto const& word) { return find(name, word).first != std::wstring::npos; }))
            {
                auto text = each->Screen.Text(Core::Terminal::Screen::MostLines);
                if (!std::all_of(words.begin(), words.end(), [&](auto const& word) { return find(text, word).first != std::wstring::npos; })) continue;
                auto [at, length] = find(text, words.front());
                auto from = text.rfind(L'\n', at);
                from = from == std::wstring::npos ? 0 : from + 1;
                // A long line from a little before it.
                if (at - from > 40) from = at - 40;
                auto to = (std::min)((std::min)(text.find(L'\n', at + length), text.size()), at + length + 160);
                hit.Line = text.substr(from, at - from) + L"\x2" + text.substr(at, length) + L"\x3" + text.substr(at + length, to - at - length);
            }
            hits.push_back(std::move(hit));
        }
        std::stable_sort(hits.begin(), hits.end(), [](auto const& a, auto const& b) { return a.Used > b.Used; });
        return hits;
    }

    void Terminals::SendOutput(Terminal& terminal, bool whole)
    {
        // Its shell is starting: what was there before stands meanwhile.
        bool held = terminal.Held != 0;
        if (held && !whole) return;
        // The window has missed some, and begins again from what is kept.
        if (terminal.Sent < terminal.Kept.First()) whole = true;
        auto message = Link::Make(Link::Type::TerminalOutput);
        message.Set(L"id", terminal.Id);
        message.Set(L"whole", whole);
        if (whole)
        {
            message.Set(L"past", (terminal.Above && (held || !terminal.Taken)) || !terminal.Console ? terminal.Past : std::wstring());
            message.Set(L"open", terminal.Console != nullptr && !held);
        }
        auto pieces = Value::MakeArray();
        if (!held)
            for (auto const& each : terminal.Kept.Pieces(whole ? 0 : terminal.Sent))
            {
                auto piece = Value::MakeObject();
                piece.Set(L"columns", static_cast<double>(each.Columns));
                piece.Set(L"rows", static_cast<double>(each.Rows));
                piece.Set(L"text", each.Text);
                pieces.Append(piece);
            }
        message.Set(L"pieces", pieces);
        m_send(message);
        terminal.Sent = terminal.Kept.Whole();
    }

    void Terminals::Run(Terminal& terminal, std::wstring const& text)
    {
        auto keys = KeysOf(terminal.Id);
        // Whole, as it was written: typed, each key would go through what the
        // user's profile binds to it, and a new line would run the first.
        if (terminal.Screen.Waits() && IsFile(keys + L".shell") && !IsFile(keys + L".line") && Core::Terminal::PutFile(keys + L".line", Core::Json::ToUtf8(text)))
            terminal.Console->Write(Core::Terminal::KeyRun);
        else terminal.Console->Write(Core::Json::ToUtf8(text) + "\r");
    }

    void Terminals::Complete(Terminal& terminal, Value const& message)
    {
        terminal.Token = TextOf(message, L"token");
        auto keys = KeysOf(terminal.Id);
        if (!terminal.Screen.Waits() || !IsFile(keys + L".shell")) return;
        auto ask = Value::MakeObject();
        ask.Set(L"token", terminal.Token);
        ask.Set(L"text", TextOf(message, L"text"));
        auto caret = message.Find(L"caret");
        ask.Set(L"caret", caret ? caret->AsNumber().value_or(0) : 0.0);
        if (Core::Terminal::PutFile(keys + L".ask", Core::Json::ToUtf8(Core::Json::WriteCompact(ask)))) terminal.Console->Write(Core::Terminal::KeyComplete);
    }

    void Terminals::SendCompleted(Terminal const& terminal)
    {
        auto said = Core::Json::Parse(TextIn(KeysOf(terminal.Id) + L".done", 1024 * 1024));
        // Another has been asked meanwhile.
        if (!said || TextOf(*said, L"token") != terminal.Token) return;
        auto message = Link::Make(Link::Type::TerminalAnswer);
        message.Set(L"id", terminal.Id);
        message.Set(L"what", L"completed");
        for (auto name : { L"token", L"from", L"length", L"all" })
            if (auto found = said->Find(name)) message.Set(name, *found);
        m_send(message);
    }

    void Terminals::SendPast(Terminal const& terminal)
    {
        auto shell = Core::Json::Parse(TextIn(KeysOf(terminal.Id) + L".shell", 1024 * 1024));
        if (!shell) return;
        auto message = Link::Make(Link::Type::TerminalAnswer);
        message.Set(L"id", terminal.Id);
        message.Set(L"what", L"past");
        auto history = Value::MakeArray();
        for (auto const& each : Core::Terminal::HistoryOf(TextIn(TextOf(*shell, L"history"), 256 * 1024))) history.Append(each);
        message.Set(L"history", history);
        if (auto names = shell->Find(L"names")) message.Set(L"names", *names);
        m_send(message);
    }

    void Terminals::Soon()
    {
        if (!m_timer.IsRunning()) m_timer.Start();
    }

    void Terminals::LookAtBusy()
    {
        bool changed = false;
        for (auto& each : m_all)
        {
            bool busy = each->Console && each->Console->Processes() > 1;
            bool named = Entitle(*each);
            changed = changed || named || busy != each->Busy;
            each->Busy = busy;
            if (named) Keep(*each);
            // One's profile takes long, and may ask something. Once it has taken
            // Past there is only the prompt to come, however busy the computer is.
            if (each->Held && GetTickCount64() - each->Held > (each->Taken ? 30000u : 4000u))
            {
                each->Held = 0;
                if (m_watched.contains(each->Id)) SendOutput(*each, true);
            }
            PutSaid(*each);
        }
        if (GetTickCount64() - m_savedAt >= SaveEvery)
        {
            m_savedAt = GetTickCount64();
            for (auto& each : m_all)
                if (each->Console && each->Screen.Changes() != each->Saved) Keep(*each, true);
        }
        if (changed) TellAll();
        if (std::none_of(m_all.begin(), m_all.end(), [](auto const& each) { return each->Console != nullptr; })) m_busyTimer.Stop();
    }

    void Terminals::WriteState()
    {
        std::vector<Core::Terminal::Told> all;
        for (auto const& each : m_all)
            if (each->Console) all.push_back({ each->Folder, NameOf(*each), each->Busy, each->Took, FileOf(each->Id), Core::Terminal::Summary(each->Screen.Runs()), each->Conversation, each->Title.empty() ? std::wstring() : ShownAs(*each) });
        auto text = all.empty() ? std::string() : Core::Terminal::Write(all);
        if (text == m_stateText) return;
        auto path = Core::Terminal::StatePath(Data());
        bool written = text.empty() ? (DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) : Core::Terminal::PutFile(path, text);
        // Tried again with the next change.
        if (written) m_stateText = text;
        WriteLogs(true);
    }

    void Terminals::WriteLogs(bool now)
    {
        if (!now && GetTickCount64() - m_loggedAt < LogEvery) return;
        m_loggedAt = GetTickCount64();
        bool made = false;
        for (auto& each : m_all)
        {
            if (!each->Console || each->Screen.Changes() == each->Logged) continue;
            if (!std::exchange(made, true))
            {
                std::error_code none;
                std::filesystem::create_directories(Core::Terminal::LogFolder(Data()), none);
            }
            if (Core::Terminal::PutFile(FileOf(each->Id), Core::Json::ToUtf8(each->Screen.Text(LoggedLines)))) each->Logged = each->Screen.Changes();
        }
    }

    void Terminals::Poll()
    {
        for (auto const& request : Core::Terminal::Take(Core::Terminal::RequestPath(Data())))
        {
            auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& each) { return !each.Hidden && Core::Terminal::SameFolder(each.Folder, request.Folder); });
            if (project == m_projects.end())
            {
                Trace::Log(L"terminals: an agent asked in a folder that is no project");
                continue;
            }
            Terminal* terminal = nullptr;
            for (auto& each : m_all)
                if (each->Project == project->Id && each->Console && (_wcsicmp(NameOf(*each).c_str(), request.Name.c_str()) == 0 || _wcsicmp(ShownAs(*each).c_str(), request.Name.c_str()) == 0)) terminal = each.get();
            if (request.What == L"stop")
            {
                // As Ctrl+C in it.
                if (terminal) terminal->Console->Write("\x03");
                Trace::Log(L"terminals: an agent stopped what runs in " + (terminal ? terminal->Id : std::wstring(L"none")));
                if (terminal) terminal->Took = request.Token;
            }
            else if (request.What == L"run" && !request.Command.empty())
            {
                if (terminal && !terminal->Busy) terminal->Console->Write(Core::Json::ToUtf8(request.Command) + "\r");
                else
                {
                    terminal = Open(project->Id, false);
                    if (terminal && terminal->Console) terminal->Command = Core::Json::ToUtf8(request.Command);
                    if (terminal) Touch(*terminal);
                }
                Trace::Log(L"terminals: an agent ran a command in " + (terminal ? terminal->Id : std::wstring(L"none")));
                if (terminal) terminal->Took = request.Token;
            }
        }
        WriteState();
    }

    void Terminals::Tie(std::wstring const& terminal, std::wstring const& conversation)
    {
        auto found = Find(terminal);
        if (!found || found->Conversation == conversation) return;
        found->Conversation = conversation;
        Keep(*found);
        WriteState();
    }

    void Terminals::Say(std::wstring const& terminal, std::wstring const& text, std::wstring const& agent)
    {
        auto found = Find(terminal);
        auto shown = Core::Terminal::Spoken(text, agent);
        if (!found || shown.empty()) return;
        if (!found->Console) Start(*found);
        if (!found->Console) return;
        if (found->Said.empty()) found->SaidAt = GetTickCount64();
        found->Said += shown;
        if (agent.empty())
        {
            found->Asked = text;
            Entitle(*found);
            Touch(*found);
            TellAll();
        }
        PutSaid(*found);
    }

    void Terminals::PutSaid(Terminal& terminal)
    {
        // An editor has the screen: when it is done.
        if (terminal.Said.empty() || !terminal.Console || terminal.Screen.Alternate()) return;
        auto const& screen = terminal.Screen;
        // Its shell is starting, unless it is one that never tells.
        if (!screen.Integrated() && GetTickCount64() - terminal.SaidAt < 10'000) return;
        auto keys = KeysOf(terminal.Id);
        auto bytes = Core::Json::ToUtf8(terminal.Said);
        if (screen.Waits() && IsFile(keys + L".shell"))
        {
            // Over the prompt, by the shell itself, which has it below again.
            if (IsFile(keys + L".say") || !Core::Terminal::PutFile(keys + L".say", bytes)) return;
            terminal.Console->Write(Core::Terminal::KeySay);
        }
        else
        {
            // Something runs: from a program beside it in the same console, so
            // that the console knows of the lines.
            if (IsFile(keys + L".said") || !Core::Terminal::PutFile(keys + L".said", bytes)) return;
            auto self = Native::Shell::ExecutablePath();
            if (!terminal.Console->Also(self.substr(0, self.find_last_of(L'\\') + 1) + L"agentur-todo.exe", L"--say " + Core::Process::Quote(keys + L".said")))
            {
                Trace::Log(L"terminals: what was said could not be written in " + terminal.Id + L", " + std::to_wstring(GetLastError()));
                DeleteFileW((keys + L".said").c_str());
            }
        }
        terminal.Said.clear();
    }

    std::vector<std::wstring> Terminals::WouldEnd() const
    {
        std::vector<std::wstring> all;
        for (auto const& each : m_all)
            if (each->Console && each->Console->Processes() > 1)
                all.push_back(Strings::Format(L"TerminalQuit", { ShownAs(*each),
                                                                 std::filesystem::path(each->Folder).filename().wstring() }));
        return all;
    }
}
