#include "pch.h"
#include "Native/PcMeter.h"
#include "Usage/Meter.h"
#include <Pdh.h>
#include <PdhMsg.h>
#include <ShlObj.h>
#include <shellapi.h>
#pragma comment(lib, "pdh.lib")

namespace Agentur::Native
{
    namespace
    {
        long long Number(FILETIME const& time) { return (static_cast<long long>(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

        /// Each instance of a counter, with what it says. Whether there are any.
        bool Each(void* counter, std::function<void(wchar_t const*, double)> const& take)
        {
            if (!counter) return false;
            DWORD size = 0, count = 0;
            constexpr DWORD Format = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100;
            if (PdhGetFormattedCounterArrayW(counter, Format, &size, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA)) return false;
            std::vector<BYTE> memory(size);
            auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(memory.data());
            if (PdhGetFormattedCounterArrayW(counter, Format, &size, &count, items) != ERROR_SUCCESS) return false;
            bool any = false;
            for (DWORD i = 0; i < count; ++i)
                if (auto const& value = items[i].FmtValue; value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA)
                {
                    any = true;
                    take(items[i].szName, value.doubleValue);
                }
            return any;
        }

        /// Where Core Temp's installer says that it is, or puts it unless it
        /// is told otherwise. Only an administrator can write to either.
        std::wstring CoreTemp()
        {
            auto there = [](std::wstring const& path) { return path.size() > 4 && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES && path.ends_with(L".exe"); };
            for (DWORD view : { RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY })
            {
                wchar_t path[MAX_PATH]{};
                DWORD size = sizeof(path);
                if (RegGetValueW(HKEY_LOCAL_MACHINE, LR"(Software\Microsoft\Windows\CurrentVersion\Uninstall\{086D343F-8E78-4AFC-81AC-D6D414AFD8AC}_is1)", L"DisplayIcon", RRF_RT_REG_SZ | view, nullptr, path, &size) == ERROR_SUCCESS && there(path)) return path;
            }
            PWSTR programs{};
            std::wstring usual;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &programs))) usual = std::wstring(programs) + L"\\Core Temp\\Core Temp.exe";
            CoTaskMemFree(programs);
            return there(usual) ? usual : std::wstring();
        }
    }

    PcMeter::~PcMeter()
    {
        if (m_query) PdhCloseQuery(m_query);
    }

    PcMeter::Reading PcMeter::Read(bool heat)
    {
        Reading reading;
        FILETIME idle{}, kernel{}, user{};
        if (GetSystemTimes(&idle, &kernel, &user))
        {
            // The kernel's has the idle time in it.
            auto free = Number(idle), all = Number(kernel) + Number(user);
            if (m_all && all > m_all) reading.Cpu = std::clamp(100.0 * (1 - static_cast<double>(free - m_idle) / static_cast<double>(all - m_all)), 0.0, 100.0);
            m_idle = free;
            m_all = all;
        }
        MEMORYSTATUSEX memory{ sizeof(memory) };
        if (GlobalMemoryStatusEx(&memory) && memory.ullTotalPhys)
        {
            reading.MemoryUsed = static_cast<double>(memory.ullTotalPhys - memory.ullAvailPhys);
            reading.Memory = 100 * reading.MemoryUsed / static_cast<double>(memory.ullTotalPhys);
        }

        wchar_t windows[MAX_PATH]{};
        GetWindowsDirectoryW(windows, MAX_PATH);
        auto there = GetLogicalDrives();
        for (wchar_t letter = L'A'; letter <= L'Z'; ++letter)
        {
            if (!(there & (1u << (letter - L'A')))) continue;
            std::wstring name{ letter, L':' };
            // Not those on a network or in a reader, which may take long to answer.
            ULARGE_INTEGER all{}, free{};
            if (GetDriveTypeW((name + L"\\").c_str()) != DRIVE_FIXED || !GetDiskFreeSpaceExW((name + L"\\").c_str(), nullptr, &all, &free) || !all.QuadPart) continue;
            auto used = static_cast<double>(all.QuadPart - free.QuadPart);
            Reading::Drive drive{ name, 100 * used / static_cast<double>(all.QuadPart), used, static_cast<double>(all.QuadPart) };
            reading.Drives.insert(letter == windows[0] ? reading.Drives.begin() : reading.Drives.end(), std::move(drive));
        }

        if (HANDLE shared = heat ? OpenFileMappingW(FILE_MAP_READ, FALSE, L"CoreTempMappingObjectEx") : nullptr)
        {
            if (auto view = MapViewOfFile(shared, FILE_MAP_READ, 0, 0, 0))
            {
                MEMORY_BASIC_INFORMATION about{};
                if (VirtualQuery(view, &about, sizeof(about))) reading.Heat = Core::Usage::HeatIn({ static_cast<char const*>(view), about.RegionSize });
                UnmapViewOfFile(view);
            }
            CloseHandle(shared);
        }
        if (heat && !reading.Heat) reading.HeatProgram = CoreTemp();

        if (!m_query)
        {
            PDH_HQUERY query{};
            if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return reading;
            m_query = query;
            PDH_HCOUNTER counter{};
            if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) == ERROR_SUCCESS) m_gpu = counter;
        }
        if (PdhCollectQueryData(m_query) != ERROR_SUCCESS) return reading;
        // As in Task Manager: the busiest engine, of all programs together.
        std::map<std::wstring, double> engines;
        if (Each(m_gpu, [&](wchar_t const* name, double value) { if (auto engine = Core::Usage::EngineIn(name)) engines[engine->second] += value; }))
            reading.Gpu = Core::Usage::Busiest(engines);
        return reading;
    }

    bool StartHeat(std::wstring const& program)
    {
        SHELLEXECUTEINFOW start{ sizeof(start) };
        // The answer to Windows' question is waited for: this thread ends after it.
        start.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        start.lpFile = program.c_str();
        start.nShow = SW_SHOWMINNOACTIVE;
        return ShellExecuteExW(&start);
    }
}
