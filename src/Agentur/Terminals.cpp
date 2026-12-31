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

    Terminals::Terminals(winrt::Windows::System::DispatcherQueue const& dispatcher, Jobs jobs, std::function<void(Value const&)> send)
        : m_dispatcher(dispatcher), m_jobs(std::move(jobs)), m_send(std::move(send))
    {
        m_timer = m_dispatcher.CreateTimer();
        m_timer.Interval(Every);
        m_timer.IsRepeating(false);
        m_timer.Tick([this](auto&&, auto&&)
        {
            if (auto watched = Find(m_watched); watched && watched->Kept.Whole() != watched->Sent) SendOutput(*watched, false);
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
        for (auto& each : m_all) each->Console.reset();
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
        auto before = m_all.size();
        std::erase_if(m_all, [&](auto const& each)
        {
            auto project = std::find_if(projects.begin(), projects.end(), [&](auto const& one) { return one.Id == each->Project; });
            bool ends = project == projects.end() || project->Hidden || gone.contains(project->Folder);
            if (ends) Trace::Log(L"terminals: " + each->Id + L" ended, its project is gone");
            return ends;
        });
        if (m_all.size() != before) TellAll();
    }

    Value Terminals::Status(Terminal const& terminal) const
    {
        auto status = Value::MakeObject();
        status.Set(L"id", terminal.Id);
        status.Set(L"project", static_cast<double>(terminal.Project));
        status.Set(L"name", NameOf(terminal));
        status.Set(L"failed", terminal.Failed);
        status.Set(L"busy", terminal.Busy);
        status.Set(L"waits", terminal.Screen.Waits());
        status.Set(L"folder", terminal.Screen.Folder());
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
            return true;
        }
        if (type != CloseTerminal && type != WatchTerminal && type != TerminalInput && type != TerminalSize && type != TerminalRun && type != TerminalComplete && type != TerminalPast) return false;
        auto id = TextOf(message, L"id");
        if (type == CloseTerminal) Close(id);
        else if (type == WatchTerminal)
        {
            m_watched = id;
            if (auto terminal = Find(id)) SendOutput(*terminal, true);
        }
        else if (auto terminal = Find(id); terminal && terminal->Console)
        {
            if (type == TerminalInput) terminal->Console->Write(Core::Json::ToUtf8(TextOf(message, L"data")));
            else if (type == TerminalRun) Run(*terminal, TextOf(message, L"text"));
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
                if (columns != terminal->Columns || rows != terminal->Rows)
                {
                    terminal->Columns = columns;
                    terminal->Rows = rows;
                    terminal->Console->Resize(columns, rows);
                    terminal->Screen.Resize(rows, columns);
                }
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
            if (each->Project == id) ++there;
        if (there >= Core::Terminal::Most) return nullptr;
        // The lowest number not taken in the project.
        while (std::any_of(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Project == id && each->Number == number; })) ++number;

        auto terminal = std::make_unique<Terminal>();
        terminal->Id = Core::Terminal::IdOf(id, number);
        terminal->Project = id;
        terminal->Number = number;
        terminal->Folder = project->Folder;
        terminal->Screen = Core::Terminal::Screen(terminal->Rows, terminal->Columns);

        auto [program, arguments] = Shell();
        Native::PseudoConsole::Options options;
        options.Program = program;
        options.Arguments = WithIntegration(program, arguments);
        options.Folder = IsFolder(project->Folder) ? project->Folder : std::wstring();
        {
            std::error_code none;
            std::filesystem::create_directories(Core::Terminal::KeysPath(Data()), none);
            // One with this number may have been here before.
            for (auto ending : { L".ask", L".done", L".line", L".shell", L".say", L".said" }) std::filesystem::remove(KeysOf(terminal->Id) + ending, none);
        }
        options.Environment = { { L"TERM_PROGRAM", L"Agentur" }, { L"COLORTERM", L"truecolor" }, { L"AGENTUR_TERMINAL", KeysOf(terminal->Id) } };
        options.Within = m_jobs(*project);
        options.Columns = terminal->Columns;
        options.Rows = terminal->Rows;
        auto alive = std::weak_ptr(m_alive);
        auto dispatcher = m_dispatcher;
        auto key = terminal->Id;
        options.Output = [this, alive, dispatcher, key](std::string_view bytes)
        {
            dispatcher.TryEnqueue([this, alive, key, bytes = std::string(bytes)]
            {
                if (!alive.lock()) return;
                auto terminal = Find(key);
                if (!terminal) return;
                terminal->Kept.Feed(bytes);
                auto before = RunsOf(terminal->Screen);
                auto answers = terminal->Screen.Answers();
                terminal->Screen.Feed(bytes);
                if (terminal->Screen.Answers() != answers) SendCompleted(*terminal);
                // A command has begun or ended: the window shows the one that failed.
                if (RunsOf(terminal->Screen) != before) TellAll();
                // The shell is there: what an agent asked for is typed now.
                if (!terminal->Command.empty() && terminal->Console) terminal->Console->Write(std::exchange(terminal->Command, {}) + "\r");
                if (!terminal->Said.empty()) PutSaid(*terminal);
                if (key == m_watched) Soon();
            });
        };
        options.Closed = [this, alive, dispatcher, key]
        {
            dispatcher.TryEnqueue([this, alive, key]
            {
                if (!alive.lock()) return;
                // Its shell has ended, so it closes, as a terminal does.
                if (auto terminal = Find(key); terminal && terminal->Console)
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
            terminal->Failed = true;
            terminal->Kept.Feed("\x1b[31m" + Core::Json::ToUtf8(Strings::Format(L"TerminalNoStart", { std::filesystem::path(program).filename().wstring() })) + "\x1b[0m\r\n");
        }
        else Trace::Log(L"terminals: " + terminal->Id + L" started");
        auto opened = terminal->Id;
        auto made = terminal.get();
        m_all.push_back(std::move(terminal));
        if (!m_busyTimer.IsRunning()) m_busyTimer.Start();
        TellAll(show ? opened : std::wstring());
        return made;
    }

    void Terminals::Close(std::wstring const& id)
    {
        auto found = std::find_if(m_all.begin(), m_all.end(), [&](auto const& each) { return each->Id == id; });
        if (found == m_all.end()) return;
        Trace::Log(L"terminals: " + id + L" closed");
        // With all that it started.
        auto gone = std::move(*found);
        m_all.erase(found);
        gone.reset();
        if (m_all.empty()) m_busyTimer.Stop();
        TellAll();
    }

    void Terminals::SendOutput(Terminal& terminal, bool whole)
    {
        // The window has missed some, and begins again from what is kept.
        if (terminal.Sent < terminal.Kept.First()) whole = true;
        auto message = Link::Make(Link::Type::TerminalOutput);
        message.Set(L"id", terminal.Id);
        message.Set(L"data", terminal.Kept.From(whole ? terminal.Kept.First() : terminal.Sent));
        message.Set(L"whole", whole);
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
            changed = changed || busy != each->Busy;
            each->Busy = busy;
            PutSaid(*each);
        }
        if (changed) TellAll();
    }

    void Terminals::WriteState()
    {
        std::vector<Core::Terminal::Told> all;
        for (auto const& each : m_all)
            if (each->Console) all.push_back({ each->Folder, NameOf(*each), each->Busy, each->Took, FileOf(each->Id), Core::Terminal::Summary(each->Screen.Runs()), each->Conversation });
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
            if (each->Screen.Changes() == each->Logged) continue;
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
                if (each->Project == project->Id && each->Console && _wcsicmp(NameOf(*each).c_str(), request.Name.c_str()) == 0) terminal = each.get();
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
        WriteState();
    }

    void Terminals::Say(std::wstring const& terminal, std::wstring const& text, bool user)
    {
        auto found = Find(terminal);
        auto shown = Core::Terminal::Spoken(text, user);
        if (!found || !found->Console || shown.empty()) return;
        if (found->Said.empty()) found->SaidAt = GetTickCount64();
        found->Said += shown;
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
                all.push_back(Strings::Format(L"TerminalQuit", { Strings::Format(L"TerminalName", { std::to_wstring(each->Number) }),
                                                                 std::filesystem::path(each->Folder).filename().wstring() }));
        return all;
    }
}
