#include "pch.h"
#include "Terminal/Terminal.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "Json.h"

namespace Agentur::Core::Terminal
{
    std::wstring IdOf(long long project, int number) { return L"t" + std::to_wstring(project) + L":" + std::to_wstring(number); }

    std::optional<std::pair<long long, int>> FromId(std::wstring const& id)
    {
        auto colon = id.find(L':');
        if (id.size() < 4 || id[0] != L't' || colon == std::wstring::npos || colon < 2 || colon + 1 >= id.size()) return std::nullopt;
        for (size_t i = 1; i < id.size(); ++i)
            if (i != colon && !iswdigit(id[i])) return std::nullopt;
        return std::pair{ _wtoi64(id.c_str() + 1), _wtoi(id.c_str() + colon + 1) };
    }

    size_t Unended(std::string_view bytes)
    {
        // A character is at most four bytes: look at the last three for its start.
        for (size_t back = 1; back <= 3 && back <= bytes.size(); ++back)
        {
            auto byte = static_cast<unsigned char>(bytes[bytes.size() - back]);
            if ((byte & 0xC0) == 0x80) continue;
            size_t length = byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC0 ? 2 : 1;
            return length > back ? back : 0;
        }
        return 0;
    }

    void Kept::Feed(std::string_view bytes)
    {
        m_bytes.append(bytes);
        m_open = Unended(m_bytes);
        if (m_bytes.size() <= MostKept) return;
        // From the start of a line, so that no escape is cut in two; or, with
        // no line ending near, from the start of a character.
        auto cut = m_bytes.size() - MostKept;
        auto line = m_bytes.find('\n', cut);
        if (line != std::string::npos && line - cut < MostKept / 4) cut = line + 1;
        else
            while (cut < m_bytes.size() && (static_cast<unsigned char>(m_bytes[cut]) & 0xC0) == 0x80) ++cut;
        m_bytes.erase(0, cut);
        m_first += cut;
    }

    std::wstring Kept::From(unsigned long long place) const
    {
        auto at = place < m_first ? 0 : static_cast<size_t>(place - m_first);
        auto end = m_bytes.size() - m_open;
        if (at >= end) return {};
        return Json::FromUtf8(std::string_view(m_bytes).substr(at, end - at));
    }

    // -------------------------------------------------- the screen, as text

    namespace
    {
        std::wstring Trimmed(std::wstring text)
        {
            auto end = text.find_last_not_of(L' ');
            text.erase(end == std::wstring::npos ? 0 : end + 1);
            return text;
        }

        /// The numbers of an escape, "2;5" as { 2, 5 }; a missing one is 0.
        std::vector<int> Numbers(std::wstring const& parameters)
        {
            std::vector<int> all{ 0 };
            for (auto c : parameters)
            {
                if (c == L';') all.push_back(0);
                else if (c >= L'0' && c <= L'9') all.back() = (std::min)(all.back() * 10 + (c - L'0'), 100000);
            }
            return all;
        }
    }

    void Screen::Feed(std::string_view bytes)
    {
        m_pending.append(bytes);
        auto open = Unended(m_pending);
        auto text = Json::FromUtf8(std::string_view(m_pending).substr(0, m_pending.size() - open));
        m_pending.erase(0, m_pending.size() - open);
        if (text.empty()) return;
        ++m_changes;
        for (auto c : text)
        {
            switch (m_in)
            {
            case 0:
                if (c == 0x1B) m_in = 1;
                else if (c == L'\r') m_column = 0;
                else if (c == L'\n') Down();
                else if (c == L'\b') m_column -= m_column > 0 ? 1 : 0;
                else if (c == L'\t') m_column = (std::min)((m_column / 8 + 1) * 8, m_columns - 1);
                else if (c >= 0x20 && c != 0x7F) Put(c);
                break;
            case 1:
                m_parameters.clear();
                // A CSI, an OSC (a title), a character set that takes one more, or one alone.
                m_in = c == L'[' ? 2 : c == L']' ? 3 : (c == L'(' || c == L')') ? 5 : 0;
                if (c == L'M' && m_row > 0) --m_row;
                break;
            case 2:
                if (c >= 0x40 && c <= 0x7E)
                {
                    Escape(c, m_parameters);
                    m_in = 0;
                }
                else if (m_parameters.size() < 64) m_parameters.push_back(c);
                break;
            case 3:
                if (c == 0x07) m_in = 0;
                else if (c == 0x1B) m_in = 4;
                break;
            case 4:
                m_in = c == L'\\' ? 0 : 3;
                break;
            default:
                m_in = 0;
            }
        }
    }

    void Screen::Put(wchar_t c)
    {
        // As a console wraps a line at its width.
        if (m_column >= m_columns)
        {
            Down();
            m_column = 0;
        }
        auto& line = Row();
        if (m_column >= MostWidth) return;
        if (line.size() < m_column) line.resize(m_column, L' ');
        if (m_column < line.size()) line[m_column] = c;
        else line.push_back(c);
        ++m_column;
    }

    void Screen::Down()
    {
        if (m_row + 1 < static_cast<int>(m_grid.size()))
        {
            ++m_row;
            return;
        }
        // At the bottom the top line goes up out of the screen.
        m_gone.push_back(Trimmed(std::move(m_grid.front())));
        if (m_gone.size() > MostLines) m_gone.pop_front();
        m_grid.erase(m_grid.begin());
        m_grid.emplace_back();
    }

    void Screen::Escape(wchar_t final, std::wstring const& parameters)
    {
        // Modes and the like, such as ?25l for the cursor: nothing that is shown.
        if (!parameters.empty() && (parameters[0] == L'?' || parameters[0] == L'>' || parameters[0] == L'='))
            return;
        auto numbers = Numbers(parameters);
        int rows = static_cast<int>(m_grid.size());
        int n = (std::max)(numbers[0], 1);
        auto row = [&](int to) { m_row = std::clamp(to, 0, rows - 1); };
        auto& line = Row();
        switch (final)
        {
        case L'A': row(m_row - n); break;
        case L'B': row(m_row + n); break;
        case L'C': m_column = (std::min)(m_column + n, m_columns - 1); break;
        case L'D': m_column = m_column > static_cast<size_t>(n) ? m_column - n : 0; break;
        case L'G': m_column = (std::min)(static_cast<size_t>(n - 1), m_columns - 1); break;
        case L'd': row(n - 1); break;
        case L'H':
        case L'f':
            row(n - 1);
            m_column = (std::min)(static_cast<size_t>((std::max)(numbers.size() > 1 ? numbers[1] : 1, 1) - 1), m_columns - 1);
            break;
        case L'K':
            if (numbers[0] == 0 && m_column < line.size()) line.resize(m_column);
            else if (numbers[0] == 1) line.replace(0, (std::min)(m_column + 1, line.size()), (std::min)(m_column + 1, line.size()), L' ');
            else if (numbers[0] == 2) line.clear();
            break;
        case L'J':
            if (numbers[0] == 0)
            {
                if (m_column < line.size()) line.resize(m_column);
                for (int i = m_row + 1; i < rows; ++i) m_grid[i].clear();
            }
            else if (numbers[0] == 1)
                for (int i = 0; i < m_row; ++i) m_grid[i].clear();
            else
                for (auto& each : m_grid) each.clear();
            break;
        case L'X':
            if (m_column < line.size()) line.replace(m_column, (std::min)(static_cast<size_t>(n), line.size() - m_column), (std::min)(static_cast<size_t>(n), line.size() - m_column), L' ');
            break;
        case L'P':
            if (m_column < line.size()) line.erase(m_column, n);
            break;
        case L'@':
            if (m_column < line.size()) line.insert(m_column, n, L' ');
            break;
        case L'L':
            for (int i = 0; i < n && m_row < rows; ++i)
            {
                m_grid.insert(m_grid.begin() + m_row, std::wstring());
                m_grid.pop_back();
            }
            break;
        case L'M':
            for (int i = 0; i < n; ++i)
            {
                m_grid.erase(m_grid.begin() + m_row);
                m_grid.emplace_back();
            }
            break;
        case L'S':
            for (int i = 0; i < n; ++i)
            {
                m_gone.push_back(Trimmed(std::move(m_grid.front())));
                if (m_gone.size() > MostLines) m_gone.pop_front();
                m_grid.erase(m_grid.begin());
                m_grid.emplace_back();
            }
            break;
        case L'T':
            for (int i = 0; i < n; ++i)
            {
                m_grid.insert(m_grid.begin(), std::wstring());
                m_grid.pop_back();
            }
            break;
        default:
            break;
        }
    }

    void Screen::Resize(int rows, int columns)
    {
        if (rows < 1 || columns < 1) return;
        m_columns = static_cast<size_t>(columns);
        while (static_cast<int>(m_grid.size()) > rows)
        {
            // Above the cursor, lines go up out of the screen; below it, the empty ones go.
            if (m_row > 0)
            {
                m_gone.push_back(Trimmed(std::move(m_grid.front())));
                if (m_gone.size() > MostLines) m_gone.pop_front();
                m_grid.erase(m_grid.begin());
                --m_row;
            }
            else m_grid.pop_back();
        }
        while (static_cast<int>(m_grid.size()) < rows) m_grid.emplace_back();
        ++m_changes;
    }

    std::wstring Screen::Text(size_t count) const
    {
        std::vector<std::wstring> all(m_gone.begin(), m_gone.end());
        for (auto const& each : m_grid) all.push_back(Trimmed(each));
        while (!all.empty() && all.back().empty()) all.pop_back();
        std::wstring text;
        for (size_t i = all.size() > count ? all.size() - count : 0; i < all.size(); ++i) text += all[i] + L"\n";
        return text;
    }

    // -------------------------------------------------- for the agents' tools

    namespace
    {
        namespace fs = std::filesystem;

        std::optional<std::wstring> ReadText(fs::path const& path)
        {
            std::error_code failed;
            auto size = fs::file_size(path, failed);
            if (failed || size > 4 * 1024 * 1024) return std::nullopt;
            std::ifstream file(path, std::ios::binary);
            if (!file) return std::nullopt;
            return Json::FromUtf8(std::string(std::istreambuf_iterator<char>(file), {}));
        }
    }

    std::wstring StatePath(std::wstring const& data) { return data + L"\\terminals.json"; }
    std::wstring LogFolder(std::wstring const& data) { return data + L"\\terminal-output"; }
    std::wstring RequestPath(std::wstring const& data) { return data + L"\\terminal-requests"; }

    std::string Write(std::vector<Told> const& all)
    {
        auto list = Json::Value::MakeArray();
        for (auto const& each : all)
        {
            auto one = Json::Value::MakeObject();
            one.Set(L"folder", each.Folder);
            one.Set(L"name", each.Name);
            one.Set(L"busy", each.Busy);
            one.Set(L"took", each.Took);
            one.Set(L"log", each.Log);
            list.Append(one);
        }
        auto whole = Json::Value::MakeObject();
        whole.Set(L"terminals", list);
        return Json::ToUtf8(Json::Write(whole));
    }

    std::vector<Told> Read(std::wstring const& path)
    {
        std::vector<Told> all;
        auto text = ReadText(path);
        auto parsed = text ? Json::Parse(*text) : std::nullopt;
        auto list = parsed ? parsed->Find(L"terminals") : nullptr;
        if (!list) return all;
        for (auto const& each : list->Items())
        {
            Told one{ Json::TextOf(each, L"folder"), Json::TextOf(each, L"name"), Json::IsSet(each, L"busy"), Json::TextOf(each, L"took"), Json::TextOf(each, L"log") };
            if (!one.Name.empty()) all.push_back(std::move(one));
        }
        return all;
    }

    bool PutFile(std::wstring const& path, std::string const& bytes)
    {
        auto part = path + L".part";
        {
            std::ofstream file(fs::path(part), std::ios::binary | std::ios::trunc);
            file << bytes;
            if (!file.flush().good()) return false;
        }
        return MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    }

    bool SameFolder(std::wstring const& a, std::wstring const& b)
    {
        auto plain = [](std::wstring text)
        {
            for (auto& c : text) c = c == L'/' ? L'\\' : static_cast<wchar_t>(towlower(c));
            while (text.size() > 3 && text.back() == L'\\') text.pop_back();
            return text;
        };
        return plain(a) == plain(b);
    }

    std::vector<Told> In(std::vector<Told> const& all, std::wstring const& folder)
    {
        std::vector<Told> found;
        for (auto const& each : all)
            if (SameFolder(each.Folder, folder)) found.push_back(each);
        return found;
    }

    bool Leave(std::wstring const& inbox, Request const& request)
    {
        static std::atomic<int> counted{ 0 };
        std::error_code failed;
        fs::create_directories(inbox, failed);
        auto name = std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counted);
        auto one = Json::Value::MakeObject();
        one.Set(L"folder", request.Folder);
        one.Set(L"what", request.What);
        one.Set(L"name", request.Name);
        one.Set(L"command", request.Command);
        one.Set(L"token", request.Token);
        return PutFile((fs::path(inbox) / (name + L".json")).wstring(), Json::ToUtf8(Json::WriteCompact(one)));
    }

    std::vector<Request> Take(std::wstring const& inbox)
    {
        std::vector<std::pair<std::wstring, Request>> found;
        std::error_code failed;
        for (fs::directory_iterator each(inbox, failed), end; !failed && each != end; each.increment(failed))
        {
            if (each->path().extension() != L".json") continue;
            auto text = ReadText(each->path());
            if (auto parsed = text ? Json::Parse(*text) : std::nullopt)
                found.push_back({ each->path().filename().wstring(), { Json::TextOf(*parsed, L"folder"), Json::TextOf(*parsed, L"what"), Json::TextOf(*parsed, L"name"),
                                                                       Json::TextOf(*parsed, L"command"), Json::TextOf(*parsed, L"token") } });
            std::error_code none;
            fs::remove(each->path(), none);
        }
        std::sort(found.begin(), found.end(), [](auto const& a, auto const& b)
        {
            auto ta = _wtoi64(a.first.c_str()), tb = _wtoi64(b.first.c_str());
            return ta != tb ? ta < tb : a.first < b.first;
        });
        std::vector<Request> all;
        for (auto& each : found) all.push_back(std::move(each.second));
        return all;
    }
}
