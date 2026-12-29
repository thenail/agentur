#include "pch.h"
#include "Library.h"
#include "Native/Tools.h"
#include "Agents/Agent.h"
#include "Store/Store.h"
#include "Trace.h"

namespace Agentur
{
    namespace Transcript = Core::Agents::Claude::Transcript;

    namespace
    {
        constexpr DWORD Settle = 1500;  // ms, for more changes to come
        constexpr DWORD Rounds = 10'000; // ms, to see who has left
        constexpr DWORD Between = 1000; // ms, from one look at who is there to the next while much else goes on
        constexpr size_t MostText = 20 * 1024 * 1024;
        constexpr size_t AtOnce = 512 * 1024;

        long long Number(DWORD high, DWORD low) { return static_cast<long long>(high) << 32 | low; }

        void ForEach(std::wstring const& pattern, std::function<void(WIN32_FIND_DATAW const&)> const& each)
        {
            WIN32_FIND_DATAW found{};
            HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (find == INVALID_HANDLE_VALUE) return;
            do each(found);
            while (FindNextFileW(find, &found));
            FindClose(find);
        }

        /// Whether it still runs, and is what wrote the file: its number may
        /// have gone to another program since.
        bool Runs(unsigned long process, FILETIME const& written)
        {
            HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, process);
            if (!handle) return false;
            FILETIME started{}, a{}, b{}, c{};
            bool runs = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT && GetProcessTimes(handle, &started, &a, &b, &c) &&
                        CompareFileTime(&started, &written) <= 0;
            CloseHandle(handle);
            return runs;
        }

        std::string ReadSmall(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) return {};
            std::string text(64 * 1024, '\0');
            DWORD read = 0;
            ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
            CloseHandle(file);
            text.resize(read);
            return text;
        }
    }

    std::wstring Library::Folder()
    {
        wchar_t folder[MAX_PATH]{};
        auto length = GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", folder, MAX_PATH);
        if (length > 0 && length < MAX_PATH) return folder;
        ExpandEnvironmentStringsW(L"%USERPROFILE%\\.claude", folder, MAX_PATH);
        return folder;
    }

    Library::Library(std::vector<File> files, std::set<std::wstring> folders, Events events)
        : m_events(std::move(events)), m_folders(std::move(folders)), m_wake(CreateEventW(nullptr, FALSE, FALSE, nullptr))
    {
        for (auto& file : files) m_known[file.Path] = { file.Size, file.Time };
        m_thread = std::thread([this] { Run(); });
    }

    Library::~Library()
    {
        m_stopping = true;
        SetEvent(m_wake);
        m_thread.join();
        CloseHandle(m_wake);
    }

    void Library::Look()
    {
        m_look = true;
        SetEvent(m_wake);
    }

    void Library::Watch(std::set<std::wstring> folders)
    {
        {
            std::lock_guard guard(m_lock);
            m_moreFolders.merge(folders);
        }
        Look();
    }

    void Library::Index(std::vector<ToIndex> files)
    {
        std::reverse(files.begin(), files.end());
        std::lock_guard guard(m_lock);
        m_toIndex = std::move(files);
        SetEvent(m_wake);
    }

    void Library::Count(std::wstring const& conversation, std::wstring const& file)
    {
        std::lock_guard guard(m_lock);
        for (auto const& each : m_toCount)
            if (each.File == file) return;
        m_toCount.push_back({ conversation, file });
        m_counting = true;
        SetEvent(m_wake);
    }

    void Library::Count(std::wstring const& conversation, std::wstring const& key, long long to, std::wstring const& program, std::vector<std::wstring> const& arguments,
                        std::vector<Core::Usage::Reply> (*replies)(std::string_view))
    {
        std::lock_guard guard(m_lock);
        for (auto& each : m_toCount)
            if (each.File == key)
            {
                each.To = (std::max)(each.To, to);
                return;
            }
        m_toCount.push_back({ conversation, key, to, program, arguments, replies });
        m_counting = true;
        SetEvent(m_wake);
    }

    bool Library::CountAsked(ToCount const& next)
    {
        try
        {
            thread_local std::unique_ptr<Core::Store::Store> store;
            if (!store) store = std::make_unique<Core::Store::Store>(Core::Store::Store::DefaultPath());
            if (store->Counted(next.File) >= next.To) return true;
            auto answer = Native::Tools::Output(next.Program, next.Arguments);
            // Not now: again when it has changed.
            if (!answer) return true;
            auto replies = next.Replies(*answer);
            store->Count(next.Conversation, next.File, next.To, replies);
            if (!replies.empty())
                for (auto const& [id, total] : store->Totals(next.Conversation)) m_events.Counted(id, total.first, total.second);
        }
        catch (Core::Store::StoreError const& e)
        {
            Trace::Log(L"library: " + e.Message);
        }
        return true;
    }

    void Library::Run()
    {
        auto watch = [](std::wstring const& folder, bool below)
        {
            return FindFirstChangeNotificationW(folder.c_str(), below, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
        };
        HANDLE projects = INVALID_HANDLE_VALUE, sessions = INVALID_HANDLE_VALUE;
        ULONGLONG changed = 0, saw = 0;
        bool moved = true;
        while (!m_stopping)
        {
            // Claude Code may be installed later than we are.
            if (projects == INVALID_HANDLE_VALUE) projects = watch(Folder() + L"\\projects", true);
            if (sessions == INVALID_HANDLE_VALUE) sessions = watch(Folder() + L"\\sessions", false);

            bool asked = m_look.exchange(false);
            if (asked || (changed && GetTickCount64() - changed >= Settle))
            {
                changed = 0;
                Scan(asked);
            }
            // Not for each file that is read for the search: with other agents
            // at work, all are gone through every other second.
            if (std::exchange(moved, false) || asked || GetTickCount64() - saw >= Between)
            {
                saw = GetTickCount64();
                SeeRunning();
            }

            bool more = false, count = false;
            {
                std::lock_guard guard(m_lock);
                count = !m_toCount.empty();
                more = count || !m_toIndex.empty();
            }
            HANDLE all[3]{ m_wake };
            DWORD handles = 1;
            for (auto handle : { projects, sessions })
                if (handle != INVALID_HANDLE_VALUE) all[handles++] = handle;
            auto waited = WaitForMultipleObjects(handles, all, FALSE, more ? 0 : changed ? Settle : Rounds);
            if (waited > WAIT_OBJECT_0 && waited < WAIT_OBJECT_0 + handles)
            {
                auto handle = all[waited - WAIT_OBJECT_0];
                if (handle == projects && !changed) changed = GetTickCount64();
                moved = moved || handle == sessions;
                if (!FindNextChangeNotification(handle))
                {
                    // Its folder is gone.
                    auto& gone = handle == projects ? projects : sessions;
                    FindCloseChangeNotification(gone);
                    gone = INVALID_HANDLE_VALUE;
                }
                // They come in crowds.
                if (!more) WaitForSingleObject(m_wake, 200);
            }
            else if (waited == WAIT_TIMEOUT && more)
            {
                if (count) CountNext();
                else
                {
                    // Most have nothing new.
                    auto until = GetTickCount64() + 100;
                    while (!m_stopping && !IndexNext() && GetTickCount64() < until)
                    {
                        std::lock_guard guard(m_lock);
                        if (m_toIndex.empty()) break;
                    }
                }
            }
        }
        for (auto handle : { projects, sessions })
            if (handle != INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle);
    }

    void Library::Scan(bool folders)
    {
        auto began = GetTickCount64();
        Seen seen;
        auto root = Folder() + L"\\projects";
        ForEach(root + L"\\*", [&](WIN32_FIND_DATAW const& folder)
        {
            if (!(folder.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || folder.cFileName[0] == L'.' || m_stopping) return;
            auto inside = root + L"\\" + folder.cFileName + L"\\";
            ForEach(inside + L"*.jsonl", [&](WIN32_FIND_DATAW const& found)
            {
                if (m_stopping) return;
                File file{ inside + found.cFileName, 0, Number(found.ftLastWriteTime.dwHighDateTime, found.ftLastWriteTime.dwLowDateTime), {} };
                // What the folder says can be old while the file is open.
                file.Size = Transcript::SizeOf(file.Path);
                seen.All.insert(file.Path);
                auto known = m_known.find(file.Path);
                if (known != m_known.end() && known->second == std::pair{ file.Size, file.Time }) return;
                m_known[file.Path] = { file.Size, file.Time };
                file.About = Transcript::Summarize(file.Path);
                if (file.About) folders = m_folders.insert(Transcript::ProjectOf(file.About->Folder)).second || folders;
                seen.Changed.push_back(std::move(file));
            });
        });
        {
            std::lock_guard guard(m_lock);
            m_folders.merge(m_moreFolders);
        }
        // Not every time: some may be on another computer.
        seen.Checked = folders;
        if (folders)
            for (auto const& folder : m_folders)
            {
                auto found = GetFileAttributesW(folder.c_str());
                if (found == INVALID_FILE_ATTRIBUTES || !(found & FILE_ATTRIBUTE_DIRECTORY)) seen.Gone.insert(folder);
            }
        if (seen.Changed.size() > 5)
            Trace::Log(L"library: " + std::to_wstring(seen.Changed.size()) + L" of " + std::to_wstring(seen.All.size()) + L" files read in " +
                       std::to_wstring(GetTickCount64() - began) + L" ms");
        if (!m_stopping) m_events.Looked(std::move(seen));
    }

    std::vector<Core::Agents::Mark> const& Library::MarksOf(Core::Agents::Agent const& agent)
    {
        // This is asked for each time anything happens, and there can be many.
        auto& [looked, marks] = m_marks[agent.Id];
        if (!looked || GetTickCount64() - looked >= 2000)
        {
            marks = agent.Open();
            looked = GetTickCount64();
        }
        return marks;
    }

    void Library::SeeRunning()
    {
        std::map<std::wstring, unsigned long> running;
        auto folder = Folder() + L"\\sessions\\";
        ForEach(folder + L"*.json", [&](WIN32_FIND_DATAW const& found)
        {
            std::wstring_view name(found.cFileName);
            // The pattern finds longer endings too.
            if (!name.ends_with(L".json")) return;
            auto about = Transcript::ParseRunning(ReadSmall(folder + found.cFileName));
            if (about && Runs(about->Process, found.ftLastWriteTime)) running[about->SessionId] = about->Process;
        });
        for (auto const& agent : Core::Agents::All())
            if (agent.Open)
                for (auto const& mark : MarksOf(agent))
                    if (Runs(mark.Process, mark.Time)) running[mark.Session] = mark.Process;
        if (m_toldRunning && running == m_running) return;
        m_toldRunning = true;
        m_running = running;
        m_events.Running(std::move(running));
    }

    void Library::CountNext()
    {
        ToCount next;
        {
            std::lock_guard guard(m_lock);
            if (m_toCount.empty()) return;
            next = m_toCount.front();
        }
        if (!next.Program.empty())
        {
            CountAsked(next);
            std::lock_guard guard(m_lock);
            m_toCount.pop_front();
            m_counting = !m_toCount.empty();
            return;
        }
        auto const& conversation = next.Conversation;
        auto const& main = next.File;
        std::vector<std::wstring> files{ main };
        // Its sub-agents write beside it, some of them in folders of their own.
        std::function<void(std::wstring const&)> below = [&](std::wstring const& folder)
        {
            std::vector<std::wstring> inside;
            ForEach(folder + L"\\*", [&](WIN32_FIND_DATAW const& found)
            {
                std::wstring_view name(found.cFileName);
                if (name[0] == L'.' || (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return;
                if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) inside.push_back(folder + L"\\" + found.cFileName);
                else if (name.ends_with(L".jsonl")) files.push_back(folder + L"\\" + found.cFileName);
            });
            for (auto const& each : inside) below(each);
        };
        if (main.ends_with(L".jsonl")) below(main.substr(0, main.size() - 6) + L"\\subagents");

        bool finished = true;
        try
        {
            thread_local std::unique_ptr<Core::Store::Store> store;
            if (!store) store = std::make_unique<Core::Store::Store>(Core::Store::Store::DefaultPath());
            for (auto const& file : files)
            {
                auto from = store->Counted(file);
                if (from == Transcript::SizeOf(file)) continue;
                // Behind what the user does.
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                auto began = GetTickCount64();
                std::vector<Core::Usage::Reply> replies;
                auto to = Transcript::Replies(file, from, [&](Core::Usage::Reply reply) { replies.push_back(std::move(reply)); });
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
                if (to - from > 1024 * 1024) Trace::Log(L"library: tokens in " + std::to_wstring((to - from) / (1024 * 1024)) + L" MB counted in " + std::to_wstring(GetTickCount64() - began) + L" ms");
                // Only a record being written now is left.
                if (to == from) continue;
                store->Count(conversation, file, to, replies);
                if (!replies.empty())
                    for (auto const& [id, total] : store->Totals(conversation)) m_events.Counted(id, total.first, total.second);
                // The rest in the next round, so that nothing waits long.
                finished = false;
                break;
            }
        }
        catch (Core::Store::StoreError const& e)
        {
            // Again when the file has changed.
            Trace::Log(L"library: " + e.Message);
        }
        if (!finished) return;
        std::lock_guard guard(m_lock);
        m_toCount.pop_front();
        m_counting = !m_toCount.empty();
    }

    bool Library::IndexNext()
    {
        ToIndex next;
        {
            std::lock_guard guard(m_lock);
            if (m_toIndex.empty()) return false;
            next = std::move(m_toIndex.back());
            m_toIndex.pop_back();
        }
        try
        {
            thread_local std::unique_ptr<Core::Store::Store> store;
            if (!store) store = std::make_unique<Core::Store::Store>(Core::Store::Store::DefaultPath());
            auto from = store->Indexed(next.Conversation);
            if (from >= next.To) return false;

            // Behind what the user does, but not in the background mode: with a
            // busy computer that stands still, and the counting and the looking
            // for new conversations wait for this thread.
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            std::vector<Core::Store::Words> words;
            Transcript::Words(next.File, from, next.To, MostText, [&](Transcript::Said const& said, bool file)
            {
                if (!said.Text.empty()) words.push_back({ L"@" + std::to_wstring(said.At), said.Time, file, said.Text });
                return !m_stopping;
            });
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
            if (m_stopping) return true;

            // A little at a time: meanwhile nothing else can be stored.
            std::vector<Core::Store::Words> some;
            size_t size = 0;
            for (auto& each : words)
            {
                size += each.Text.size();
                some.push_back(std::move(each));
                if (size < AtOnce) continue;
                store->Index(next.Conversation, some, 0);
                some.clear();
                size = 0;
                Sleep(20);
            }
            store->Index(next.Conversation, some, next.To);
        }
        catch (Core::Store::StoreError const& e)
        {
            Trace::Log(L"library: " + e.Message);
            std::lock_guard guard(m_lock);
            m_toIndex.clear();
        }
        return true;
    }

    Worker::Worker(int priority)
    {
        m_thread = std::thread([this, priority]
        {
            SetThreadPriority(GetCurrentThread(), priority);
            for (;;)
            {
                std::function<void()> work;
                {
                    std::unique_lock lock(m_lock);
                    m_wake.wait(lock, [this] { return m_stopping || !m_work.empty(); });
                    if (m_stopping) return;
                    work = std::move(m_work.front());
                    m_work.pop_front();
                }
                work();
            }
        });
    }

    Worker::~Worker()
    {
        {
            std::lock_guard guard(m_lock);
            m_stopping = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }

    void Worker::Post(std::function<void()> work)
    {
        {
            std::lock_guard guard(m_lock);
            m_work.push_back(std::move(work));
        }
        m_wake.notify_one();
    }
}
