#include "pch.h"
#include "Agents/Acp/Listing.h"
#include "Agents/Acp/Session.h"
#include "Times.h"

namespace Agentur::Core::Agents::Acp
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        /// Pages, should one always say that there are more.
        constexpr int Most = 100;

        /// Where Copilot keeps its conversations, a folder for each.
        std::wstring Root()
        {
            wchar_t home[MAX_PATH]{};
            auto length = GetEnvironmentVariableW(L"COPILOT_HOME", home, MAX_PATH);
            if (!length || length >= MAX_PATH) ExpandEnvironmentStringsW(L"%USERPROFILE%\\.copilot", home, MAX_PATH);
            return std::wstring(home) + L"\\session-state\\";
        }
    }

    void Listing::Start() { m_send(Initialize(++m_asked)); }

    void Listing::Next(std::wstring const& cursor)
    {
        auto params = Value::MakeObject();
        if (!cursor.empty()) params.Set(L"cursor", cursor);
        m_send(Message(++m_asked, L"session/list", params));
    }

    void Listing::Receive(std::string_view line)
    {
        auto message = Json::Parse(Json::FromUtf8(line));
        if (!message || m_done || !TextOf(*message, L"method").empty()) return;
        auto id = message->Find(L"id");
        if (!id || id->AsInt() != m_asked) return;
        auto result = message->Find(L"result");
        if (!result)
        {
            m_done = true;
            return;
        }
        if (m_asked == 1) return Next({});
        if (auto sessions = result->Find(L"sessions"))
            for (auto const& each : sessions->Items())
            {
                Entry entry{ TextOf(each, L"sessionId"), TextOf(each, L"cwd"), TextOf(each, L"title"), Time::Parse(TextOf(each, L"updatedAt")) };
                if (!entry.Id.empty() && !entry.Folder.empty()) m_entries.push_back(std::move(entry));
            }
        auto cursor = TextOf(*result, L"nextCursor");
        if (!cursor.empty() && m_asked <= Most) return Next(cursor);
        m_done = m_whole = true;
    }

    unsigned long ProcessIn(std::wstring_view file)
    {
        constexpr std::wstring_view before = L"inuse.", after = L".lock";
        if (!file.starts_with(before) || !file.ends_with(after) || file.size() <= before.size() + after.size()) return 0;
        auto number = file.substr(before.size(), file.size() - before.size() - after.size());
        if (number.size() > 9 || number.find_first_not_of(L"0123456789") != std::wstring_view::npos) return 0;
        return std::wcstoul(std::wstring(number).c_str(), nullptr, 10);
    }

    std::vector<Mark> Marks()
    {
        auto root = Root();
        std::vector<Mark> marks;
        auto each = [](std::wstring const& pattern, auto&& take)
        {
            WIN32_FIND_DATAW found{};
            auto search = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (search == INVALID_HANDLE_VALUE) return;
            do take(found);
            while (FindNextFileW(search, &found));
            FindClose(search);
        };
        each(root + L"*", [&](WIN32_FIND_DATAW const& folder)
        {
            if (!(folder.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || folder.cFileName[0] == L'.') return;
            std::wstring session(folder.cFileName);
            each(root + session + L"\\inuse.*.lock", [&](WIN32_FIND_DATAW const& found)
            {
                if (auto process = ProcessIn(found.cFileName)) marks.push_back({ session, process, found.ftLastWriteTime });
            });
        });
        return marks;
    }

    double Changed(std::wstring const& session)
    {
        // The id came from a process: it is a name, and not a way elsewhere.
        if (session.empty() || session.find_first_of(L"\\/:.*?") != std::wstring::npos) return 0;
        WIN32_FILE_ATTRIBUTE_DATA found{};
        if (!GetFileAttributesExW((Root() + session + L"\\events.jsonl").c_str(), GetFileExInfoStandard, &found)) return 0;
        auto time = static_cast<unsigned long long>(found.ftLastWriteTime.dwHighDateTime) << 32 | found.ftLastWriteTime.dwLowDateTime;
        return static_cast<double>(time / 10'000) - 11'644'473'600'000.0;
    }
}
