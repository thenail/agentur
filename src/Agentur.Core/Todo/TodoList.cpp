#include "pch.h"
#include "Todo/TodoList.h"
#include "Times.h"
#include <chrono>

namespace Agentur::Core::Todo
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        constexpr double KeptDone = 90 * 24 * 60 * 60 * 1000.0;
        constexpr LONGLONG Largest = 16 * 1024 * 1024;

        double Number(Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(0) : 0;
        }

        std::optional<std::chrono::sys_days> DayOf(std::wstring_view text)
        {
            if (text.size() != 10 || text[4] != L'-' || text[7] != L'-') return std::nullopt;
            for (size_t i = 0; i < text.size(); ++i)
                if (i != 4 && i != 7 && (text[i] < L'0' || text[i] > L'9')) return std::nullopt;
            auto part = [&](size_t at, size_t count) { return _wtoi(std::wstring(text.substr(at, count)).c_str()); };
            std::chrono::year_month_day day{ std::chrono::year(part(0, 4)), std::chrono::month(static_cast<unsigned>(part(5, 2))), std::chrono::day(static_cast<unsigned>(part(8, 2))) };
            if (!day.ok()) return std::nullopt;
            return std::chrono::sys_days(day);
        }

        std::wstring Plain(std::wstring_view folder)
        {
            std::wstring plain(folder);
            std::replace(plain.begin(), plain.end(), L'/', L'\\');
            while (plain.size() > 3 && plain.back() == L'\\') plain.pop_back();
            return plain;
        }

        struct Handle
        {
            HANDLE Is{ INVALID_HANDLE_VALUE };
            ~Handle() { if (*this) CloseHandle(Is); }
            explicit operator bool() const { return Is != INVALID_HANDLE_VALUE; }
        };
    }

    Item* List::Find(int number)
    {
        auto found = std::find_if(Items.begin(), Items.end(), [&](auto const& each) { return each.Number == number; });
        return found == Items.end() ? nullptr : &*found;
    }

    Item& List::Add(Item item)
    {
        item.Number = ++Last;
        Items.push_back(std::move(item));
        return Items.back();
    }

    Value List::ToJson() const
    {
        auto items = Value::MakeArray();
        for (auto const& item : Items)
        {
            auto each = Value::MakeObject();
            each.Set(L"number", item.Number);
            each.Set(L"title", item.Title);
            if (!item.Text.empty()) each.Set(L"text", item.Text);
            if (!item.Due.empty()) each.Set(L"due", item.Due);
            if (!item.Group.empty()) each.Set(L"group", item.Group);
            if (!item.Feature.empty()) each.Set(L"feature", item.Feature);
            if (item.ForUser) each.Set(L"forUser", true);
            each.Set(L"added", item.Added);
            if (item.Done > 0) each.Set(L"done", item.Done);
            items.Append(each);
        }
        auto value = Value::MakeObject();
        value.Set(L"last", Last);
        value.Set(L"items", items);
        return value;
    }

    std::optional<List> List::FromJson(Value const& value)
    {
        auto items = value.Find(L"items");
        if (!items || items->GetKind() != Value::Kind::Array) return std::nullopt;
        List list{ static_cast<int>(Number(value, L"last")), {} };
        for (auto const& each : items->Items())
        {
            Item item{ static_cast<int>(Number(each, L"number")), {}, TextOf(each, L"title"), TextOf(each, L"text"),
                       TextOf(each, L"due"), TextOf(each, L"group"), Json::IsSet(each, L"forUser"), Number(each, L"added"), Number(each, L"done"), TextOf(each, L"feature") };
            if (!IsDay(item.Due)) item.Due.clear();
            list.Last = (std::max)(list.Last, item.Number);
            list.Items.push_back(std::move(item));
        }
        return list;
    }

    bool IsDay(std::wstring_view text) { return DayOf(text).has_value(); }

    std::wstring Today()
    {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t text[16]{};
        swprintf_s(text, L"%04u-%02u-%02u", now.wYear, now.wMonth, now.wDay);
        return text;
    }

    int DaysTo(std::wstring_view from, std::wstring_view to)
    {
        auto a = DayOf(from), b = DayOf(to);
        return a && b ? static_cast<int>((*b - *a).count()) : 0;
    }

    bool SameFolder(std::wstring_view a, std::wstring_view b)
    {
        auto x = Plain(a), y = Plain(b);
        return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE) == CSTR_EQUAL;
    }

    File::File(std::wstring_view project) : m_project(Plain(project)), m_path(m_project + L"\\.agentur\\todo.json") {}

    bool File::Exists() const { return GetFileAttributesW(m_path.c_str()) != INVALID_FILE_ATTRIBUTES; }

    std::optional<List> File::Read() const
    {
        // Others may put a new one in its place meanwhile.
        Handle file{ CreateFileW(m_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
        if (!file)
        {
            auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return List{};
            return std::nullopt;
        }
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file.Is, &size) || size.QuadPart > Largest) return std::nullopt;
        std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
        DWORD read = 0;
        if (!ReadFile(file.Is, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size()) return std::nullopt;
        auto value = Json::Parse(Json::FromUtf8(bytes));
        auto list = value ? List::FromJson(*value) : std::nullopt;
        if (list)
            for (auto& each : list->Items) each.Project = m_project;
        return list;
    }

    bool File::Change(std::function<void(List&)> const& change) const
    {
        auto folder = m_path.substr(0, m_path.find_last_of(L'\\'));
        // Only this one: a project that is gone stays gone.
        if (CreateDirectoryW(folder.c_str(), nullptr))
        {
            // Written once, so that whoever wants the list in git can take it away.
            Handle ignore{ CreateFileW((folder + L"\\.gitignore").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr) };
            DWORD written = 0;
            if (!ignore || !WriteFile(ignore.Is, "*\n", 2, &written, nullptr)) return false;
        }
        else if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
        // Whoever has this file open is the one who writes. Windows closes
        // it, and takes it away, also when that process is ended.
        Handle turn;
        for (int tried = 0; !turn; ++tried)
        {
            turn.Is = CreateFileW((m_path + L".lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (turn) break;
            if (tried == 100) return false;
            Sleep(20);
        }
        auto list = Read();
        if (!list) return false;
        auto before = *list;
        change(*list);
        for (auto& each : list->Items) each.Project = m_project;
        if (*list == before) return true;
        auto old = Time::Now() - KeptDone;
        std::erase_if(list->Items, [&](auto const& each) { return each.Done > 0 && each.Done < old; });

        auto temp = m_path + L".tmp";
        {
            Handle file{ CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) };
            auto bytes = Json::ToUtf8(Json::Write(list->ToJson()));
            DWORD written = 0;
            if (!file || !WriteFile(file.Is, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written != bytes.size()) return false;
        }
        // Somebody may be reading the one before.
        for (int tried = 0; tried < 50; ++tried)
        {
            if (MoveFileExW(temp.c_str(), m_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
            Sleep(20);
        }
        DeleteFileW(temp.c_str());
        return false;
    }
}
