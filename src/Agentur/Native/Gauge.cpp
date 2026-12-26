#include "pch.h"
#include "Native/Gauge.h"
#include "Trace.h"
#include <Pdh.h>
#include <PdhMsg.h>
#include <Psapi.h>
#include <TlHelp32.h>
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "version.lib")

namespace Agentur::Native
{
    using namespace Core::Usage;

    namespace
    {
        long long Number(FILETIME const& time) { return (static_cast<long long>(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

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

    std::vector<DWORD> Gauge::Own(Job const& agents)
    {
        std::multimap<DWORD, DWORD> children;
        auto all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (all == INVALID_HANDLE_VALUE) return { GetCurrentProcessId() };
        PROCESSENTRY32W entry{ sizeof(entry) };
        for (auto more = Process32FirstW(all, &entry); more; more = Process32NextW(all, &entry)) children.emplace(entry.th32ParentProcessID, entry.th32ProcessID);
        CloseHandle(all);

        // 0 for an agent's.
        auto began = [&](DWORD id)
        {
            FILETIME begun{}, none{};
            if (auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id))
            {
                if (!agents.Has(handle)) GetProcessTimes(handle, &begun, &none, &none, &none);
                CloseHandle(handle);
            }
            return Number(begun);
        };
        std::vector<DWORD> own{ GetCurrentProcessId() };
        for (size_t at = 0; at < own.size() && own.size() < 200; ++at)
        {
            auto parent = own[at];
            auto since = began(parent);
            for (auto [child, end] = children.equal_range(parent); child != end; ++child)
            {
                auto id = child->second;
                // Older than its parent: that of another with the same number.
                if (id && id != parent && since && began(id) >= since) own.push_back(id);
            }
        }
        return own;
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

    Reading Gauge::Read(std::vector<Agent> const& agents, Job const& within, bool all)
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

        auto add = [&](Group& group, std::vector<DWORD> const& ids)
        {
            for (auto id : ids)
                if (auto process = ReadProcess(id))
                {
                    if (auto found = engines.find(id); found != engines.end()) process->Engines = found->second;
                    group.Processes.push_back(std::move(*process));
                }
        };
        for (auto const& agent : agents)
        {
            Group group{ agent.Conversation, agent.Project, agent.Run };
            add(group, agent.In->Processes());
            // After its processes, so that these never have used more.
            group.Seconds = agent.In->Seconds();
            reading.Groups.push_back(std::move(group));
        }
        if (all)
        {
            Group own;
            add(own, Own(within));
            reading.Groups.push_back(std::move(own));
        }
        return reading;
    }
}
