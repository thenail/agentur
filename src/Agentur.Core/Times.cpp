#include "pch.h"
#include "Times.h"
#include <chrono>
#include <cwctype>

namespace Agentur::Core::Time
{
    namespace
    {
        constexpr double Epoch = 11644473600000.0; // 1970, in FILETIME's milliseconds

        SYSTEMTIME Local(double time)
        {
            auto ticks = static_cast<ULONGLONG>((time + Epoch) * 10000);
            FILETIME file{ static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32) };
            SYSTEMTIME utc{}, local{};
            FileTimeToSystemTime(&file, &utc);
            SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
            return local;
        }

        /// Whole days since some day long ago, by the user's own midnight.
        long long Day(SYSTEMTIME day)
        {
            day.wHour = day.wMinute = day.wSecond = day.wMilliseconds = 0;
            FILETIME file{};
            SystemTimeToFileTime(&day, &file);
            return static_cast<long long>((static_cast<ULONGLONG>(file.dwHighDateTime) << 32 | file.dwLowDateTime) / 864000000000ull);
        }

        std::wstring Date(SYSTEMTIME const& day, DWORD flags, wchar_t const* format, std::wstring const& language)
        {
            wchar_t text[80]{};
            GetDateFormatEx(language.empty() ? LOCALE_NAME_USER_DEFAULT : language.c_str(), flags, &day, format, text, 80, nullptr);
            return text;
        }
    }

    double Now()
    {
        using namespace std::chrono;
        return static_cast<double>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
    }

    double Parse(std::wstring_view iso)
    {
        int year = 0, month = 0, day = 0, hour = 0, minute = 0;
        double second = 0;
        std::wstring text(iso);
        if (swscanf_s(text.c_str(), L"%d-%d-%dT%d:%d:%lf", &year, &month, &day, &hour, &minute, &second) != 6) return 0;
        SYSTEMTIME time{ static_cast<WORD>(year), static_cast<WORD>(month), 0, static_cast<WORD>(day), static_cast<WORD>(hour), static_cast<WORD>(minute) };
        FILETIME file{};
        if (!SystemTimeToFileTime(&time, &file)) return 0;
        return static_cast<double>((static_cast<ULONGLONG>(file.dwHighDateTime) << 32 | file.dwLowDateTime) / 10000) - Epoch + second * 1000;
    }

    std::wstring Clock(double time)
    {
        auto local = Local(time);
        wchar_t text[40]{};
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, text, 40);
        return text;
    }

    std::wstring Ahead(double time, double now, std::wstring const& language)
    {
        constexpr double OneDay = 24 * 60 * 60 * 1000.0;
        if (time - now >= 6 * OneDay) return Date(Local(time), DATE_SHORTDATE, nullptr, {});
        return time - now < OneDay ? Clock(time) : Date(Local(time), 0, L"ddd", language) + L" " + Clock(time);
    }

    std::wstring Ago(double time, double now, Chat::Say const& say, std::wstring const& language)
    {
        if (time <= 0) return {};
        auto then = Local(time);
        auto days = Day(Local(now)) - Day(then);
        if (days <= 0) return Clock(time);
        if (days == 1) return say(L"Yesterday", {});
        if (days >= 7) return Date(then, DATE_SHORTDATE, nullptr, {});
        auto name = Date(then, 0, L"dddd", language);
        if (!name.empty()) name[0] = static_cast<wchar_t>(std::towupper(name[0]));
        return name;
    }

    std::wstring Day(double time, double now, Chat::Say const& say, std::wstring const& language)
    {
        return Day(Local(now)) <= Day(Local(time)) ? say(L"Today", {}) : Ago(time, now, say, language);
    }

    std::wstring Short(double time, double now, Chat::Say const& say)
    {
        if (time <= 0) return {};
        auto minutes = static_cast<long long>((now - time) / 60000);
        if (minutes < 1) return say(L"ShortNow", {});
        std::pair<long long, wchar_t const*> const units[]{ { 365 * 24 * 60, L"ShortYears" }, { 7 * 24 * 60, L"ShortWeeks" }, { 24 * 60, L"ShortDays" }, { 60, L"ShortHours" } };
        for (auto const& [length, name] : units)
            if (minutes >= length) return say(name, { std::to_wstring(minutes / length) });
        return say(L"ShortMinutes", { std::to_wstring(minutes) });
    }
}
