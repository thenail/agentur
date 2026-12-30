#include "pch.h"
#include "Native/Gauge.h"
#include "Trace.h"
#include <Pdh.h>
#include <PdhMsg.h>
#include <Psapi.h>
#include <winternl.h>
#pragma comment(lib, "ntdll.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "version.lib")

namespace Agentur::Native
{
    using namespace Core::Usage;

    namespace
    {
        long long Number(FILETIME const& time) { return (static_cast<long long>(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

        /// One entry of the list of all processes. winternl.h has most of it
        /// as reserved.
        struct Entry
        {
            ULONG Next, Threads;
            LARGE_INTEGER PrivateMemory;
            ULONG Faults, MostThreads;
            ULONGLONG Cycles;
            LARGE_INTEGER Began, User, Kernel;
            UNICODE_STRING File;
            LONG Priority;
            HANDLE Id, Parent;
        };
        static_assert(offsetof(Entry, File) == offsetof(SYSTEM_PROCESS_INFORMATION, ImageName) && offsetof(Entry, Id) == offsetof(SYSTEM_PROCESS_INFORMATION, UniqueProcessId));

        /// How long a program is taken to work in the same folder.
        constexpr double Settled = 30;

        /// The folder that a program works in; empty when Windows does not say.
        std::wstring FolderOf(HANDLE process)
        {
            PROCESS_BASIC_INFORMATION about{};
            if (NtQueryInformationProcess(process, ProcessBasicInformation, &about, sizeof(about), nullptr) < 0 || !about.PebBaseAddress) return {};
            auto read = [&](void const* from, void* to, size_t size) { SIZE_T done = 0; return ReadProcessMemory(process, from, to, size, &done) && done == size; };
            // The same in every 64-bit Windows: the folder is where the
            // parameters say their "CurrentDirectory" is.
            constexpr size_t CurrentDirectory = 0x38;
            BYTE const* parameters = nullptr;
            UNICODE_STRING folder{};
            if (!read(reinterpret_cast<BYTE const*>(about.PebBaseAddress) + offsetof(PEB, ProcessParameters), &parameters, sizeof(parameters)) || !parameters) return {};
            if (!read(parameters + CurrentDirectory, &folder, sizeof(folder)) || !folder.Length || !folder.Buffer) return {};
            std::wstring text(folder.Length / sizeof(wchar_t), L'\0');
            return read(folder.Buffer, text.data(), text.size() * sizeof(wchar_t)) ? text : std::wstring();
        }

        /// As the program calls itself: "Claude Code" for claude.exe.
        std::wstring Description(std::wstring const& path)
        {
            DWORD none = 0;
            auto size = GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, path.c_str(), &none);
            std::vector<BYTE> data(size);
            if (!size || !GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, path.c_str(), 0, size, data.data())) return {};
            struct Language { WORD Is, Page; } const* languages = nullptr;
            UINT length = 0;
            if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(const_cast<Language**>(&languages)), &length) || length < sizeof(Language)) return {};
            wchar_t key[64]{};
            swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", languages->Is, languages->Page);
            wchar_t const* text = nullptr;
            if (!VerQueryValueW(data.data(), key, reinterpret_cast<void**>(const_cast<wchar_t**>(&text)), &length) || !length) return {};
            std::wstring name(text, wcsnlen(text, length));
            std::replace_if(name.begin(), name.end(), [](wchar_t c) { return c < L' '; }, L' ');
            while (!name.empty() && name.back() == L' ') name.pop_back();
            name.erase(0, name.find_first_not_of(L' '));
            return name;
        }
    }

    Gauge::~Gauge()
    {
        if (m_query) PdhCloseQuery(m_query);
    }

    double Gauge::MemoryOfPc()
    {
        MEMORYSTATUSEX memory{ sizeof(memory) };
        return GlobalMemoryStatusEx(&memory) ? static_cast<double>(memory.ullTotalPhys) : 0;
    }

    std::wstring const& Gauge::NameOf(std::wstring const& path)
    {
        auto known = m_names.find(path);
        if (known != m_names.end()) return known->second;
        // Compilers in temporary folders have a new path every time.
        if (m_names.size() > 1000) m_names.clear();
        auto name = Description(path);
        if (name.empty())
        {
            name = path.substr(path.find_last_of(L'\\') + 1);
            if (auto dot = name.rfind(L'.'); dot != std::wstring::npos && dot) name.resize(dot);
        }
        return m_names[path] = name;
    }

    std::optional<Process> Gauge::ReadProcess(DWORD id)
    {
        auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
        if (!handle) return std::nullopt;
        Process process;
        process.Id = id;
        FILETIME began{}, ended{}, kernel{}, user{};
        GetProcessTimes(handle, &began, &ended, &kernel, &user);
        process.Began = Number(began);
        // Which command it is for goes by who started it.
        PROCESS_BASIC_INFORMATION about{};
        if (NtQueryInformationProcess(handle, ProcessBasicInformation, &about, sizeof(about), nullptr) >= 0) process.Parent = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(about.Reserved3));
        process.Seconds = static_cast<double>(Number(kernel) + Number(user)) / 1e7;
        // Windows 10 has no private working set to tell of here.
        PROCESS_MEMORY_COUNTERS_EX2 memory{ sizeof(memory) };
        if (GetProcessMemoryInfo(handle, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) process.Memory = static_cast<double>(memory.PrivateWorkingSetSize);
        else
        {
            PROCESS_MEMORY_COUNTERS_EX less{ sizeof(less) };
            GetProcessMemoryInfo(handle, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&less), sizeof(less));
            memory.PrivateUsage = less.PrivateUsage;
            process.Memory = static_cast<double>((std::min)(less.WorkingSetSize, less.PrivateUsage));
        }
        process.Reserved = static_cast<double>(memory.PrivateUsage);
        CloseHandle(handle);
        auto path = ProgramOf(id);
        // It has ended, and only its number is left.
        if (path.empty()) return std::nullopt;
        process.Program = NameOf(path);
        return process;
    }

    std::vector<Gauge::Listed> Gauge::All()
    {
        std::vector<BYTE> memory(1 << 20);
        ULONG needed = 0;
        NTSTATUS status = 0;
        // It may have grown by the next time.
        for (int tries = 0; tries < 5 && (status = NtQuerySystemInformation(SystemProcessInformation, memory.data(), static_cast<ULONG>(memory.size()), &needed)) < 0; ++tries)
            memory.resize((std::max)(memory.size(), static_cast<size_t>(needed)) + (1 << 18));
        std::vector<Listed> all;
        if (status < 0) return all;
        for (auto at = memory.data();;)
        {
            auto const& entry = *reinterpret_cast<Entry const*>(at);
            // Not the one that stands for idle time.
            if (entry.Id)
            {
                Listed one;
                one.Is.Id = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(entry.Id));
                one.Is.Began = entry.Began.QuadPart;
                one.Is.Seconds = static_cast<double>(entry.User.QuadPart + entry.Kernel.QuadPart) / 1e7;
                one.Is.Memory = static_cast<double>(entry.PrivateMemory.QuadPart);
                one.Is.Reserved = static_cast<double>(reinterpret_cast<SYSTEM_PROCESS_INFORMATION const*>(at)->PrivatePageCount);
                one.Parent = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(entry.Parent));
                if (entry.File.Buffer) one.File.assign(entry.File.Buffer, entry.File.Length / sizeof(wchar_t));
                all.push_back(std::move(one));
            }
            if (!entry.Next) return all;
            at += entry.Next;
        }
    }

    std::set<DWORD> Gauge::Own(std::vector<Listed> const& all, std::set<DWORD> const& agents)
    {
        std::multimap<DWORD, Listed const*> children;
        std::vector<std::pair<DWORD, long long>> found;
        for (auto const& each : all)
        {
            children.emplace(each.Parent, &each);
            if (each.Is.Id == GetCurrentProcessId()) found.emplace_back(each.Is.Id, each.Is.Began);
        }
        std::set<DWORD> own{ GetCurrentProcessId() };
        for (size_t at = 0; at < found.size(); ++at)
        {
            auto [parent, since] = found[at];
            for (auto [child, end] = children.equal_range(parent); child != end; ++child)
            {
                auto const& is = child->second->Is;
                // Older than its parent: that of another with the same number.
                if (is.Began >= since && !agents.contains(is.Id) && own.insert(is.Id).second) found.emplace_back(is.Id, is.Began);
            }
        }
        return own;
    }

    Gauge::Place const& Gauge::PlaceOf(Listed const& program, double now)
    {
        auto& place = m_places[program.Is.Id];
        if (place.Began == program.Is.Began && now - place.At < Settled) return place;
        // Its file stays the same.
        if (place.Began != program.Is.Began) place = { program.Is.Began, now, ProgramOf(program.Is.Id), {} };
        place.At = now;
        if (auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, program.Is.Id))
        {
            place.Folder = FolderOf(process);
            CloseHandle(process);
        }
        return place;
    }

    bool Gauge::ReadGpu(std::map<DWORD, std::map<std::wstring, double>>& engines)
    {
        if (!m_query)
        {
            PDH_HQUERY query{};
            PDH_HCOUNTER counter{};
            if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return false;
            if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) != ERROR_SUCCESS)
            {
                PdhCloseQuery(query);
                return false;
            }
            m_query = query;
            m_counter = counter;
        }
        // The first time there is nothing to compare with yet.
        if (PdhCollectQueryData(m_query) != ERROR_SUCCESS) return false;
        DWORD size = 0, count = 0;
        constexpr DWORD Format = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100;
        if (PdhGetFormattedCounterArrayW(m_counter, Format, &size, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA)) return false;
        std::vector<BYTE> memory(size);
        auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(memory.data());
        if (PdhGetFormattedCounterArrayW(m_counter, Format, &size, &count, items) != ERROR_SUCCESS) return false;
        for (DWORD i = 0; i < count; ++i)
            if (auto const& value = items[i].FmtValue; (value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA) && value.doubleValue > 0)
                if (auto engine = EngineIn(items[i].szName)) engines[engine->first][engine->second] += value.doubleValue;
        return count > 0;
    }

    Reading Gauge::Read(std::vector<Agent> const& agents, Job const& within, bool all, Folders const& folders)
    {
        Reading reading;
        reading.Processors = static_cast<int>((std::max)(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), 1ul));
        std::map<DWORD, std::map<std::wstring, double>> engines;
        auto began = GetTickCount64();
        if (all)
        {
            reading.Gpu = ReadGpu(engines);
            if (auto took = GetTickCount64() - began; took > 100) Trace::Log(L"resources: " + std::to_wstring(took) + L" ms for the graphics card");
        }
        else if (m_query)
        {
            PdhCloseQuery(std::exchange(m_query, nullptr));
            m_counter = nullptr;
        }

        LARGE_INTEGER now{}, second{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&second);
        reading.At = static_cast<double>(now.QuadPart) / static_cast<double>(second.QuadPart);

        auto listed = all ? All() : std::vector<Listed>();
        FILETIME idle{}, kernel{}, user{};
        // The kernel's has the idle time in it.
        if (all && GetSystemTimes(&idle, &kernel, &user)) reading.Busy = static_cast<double>(Number(kernel) + Number(user) - Number(idle)) / 1e7;

        auto add = [&](Group& group, Process process)
        {
            if (auto found = engines.find(process.Id); found != engines.end()) process.Engines = found->second;
            group.Processes.push_back(std::move(process));
        };
        // After the list, so that one that has just started is not taken for
        // something else.
        std::set<DWORD> taken;
        if (all)
            for (auto id : within.Processes()) taken.insert(id);
        for (auto const& agent : agents)
        {
            Group group{ agent.Conversation, agent.Project, agent.Run };
            group.Commands = agent.Commands;
            for (auto id : agent.In->Processes())
            {
                taken.insert(id);
                if (auto process = ReadProcess(id)) add(group, std::move(*process));
            }
            // After its processes, so that these never have used more.
            group.Seconds = agent.In->Seconds();
            reading.Groups.push_back(std::move(group));
        }
        if (!all) return reading;

        auto owned = Own(listed, taken);
        Group own, rest;
        rest.Rest = true;
        std::erase_if(listed, [&](auto const& each) { return taken.contains(each.Is.Id); });
        std::vector<Runs> runs;
        for (auto& each : listed)
        {
            auto const& place = PlaceOf(each, reading.At);
            each.Is.Program = place.Path.empty() ? each.File.substr(0, each.File.rfind(L'.')) : NameOf(place.Path);
            runs.push_back({ each.Is.Id, each.Parent, each.Is.Began, place.Folder, place.Path });
        }
        auto owners = Owners(runs, folders);
        std::map<long long, Group> outside;
        for (size_t i = 0; i < listed.size(); ++i)
        {
            auto& each = listed[i];
            if (owned.contains(each.Is.Id)) add(own, std::move(each.Is));
            else if (!owners[i]) add(rest, std::move(each.Is));
            else
            {
                auto& group = outside[owners[i]];
                group.Project = owners[i];
                add(group, std::move(each.Is));
            }
        }
        std::erase_if(m_places, [&](auto const& each) { return each.second.At < reading.At - 2 * Settled; });
        reading.Groups.push_back(std::move(own));
        for (auto& [project, group] : outside) reading.Groups.push_back(std::move(group));
        reading.Groups.push_back(std::move(rest));
        return reading;
    }
}
