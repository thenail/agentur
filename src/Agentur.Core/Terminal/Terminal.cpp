#include "pch.h"
#include "Terminal/Terminal.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cwctype>
#include <set>
#include <vector>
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
                m_osc.clear();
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
                // An OSC: a title, or what the shell tells (Integration).
                if (c == 0x07)
                {
                    m_in = 0;
                    Osc(std::exchange(m_osc, {}));
                }
                else if (c == 0x1B) m_in = 4;
                else if (m_osc.size() < 8192) m_osc.push_back(c);
                break;
            case 4:
                if (c == L'\\')
                {
                    m_in = 0;
                    Osc(std::exchange(m_osc, {}));
                }
                else m_in = 3;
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
        GoUp(std::move(m_grid.front()));
        m_grid.erase(m_grid.begin());
        m_grid.emplace_back();
    }

    void Screen::GoUp(std::wstring line)
    {
        m_gone.push_back(Trimmed(std::move(line)));
        ++m_goneAll;
        if (m_gone.size() > MostLines) m_gone.pop_front();
    }

    std::wstring Screen::LinesFrom(unsigned long long line) const
    {
        auto firstKept = m_goneAll - m_gone.size();
        auto now = LineNow();
        std::wstring text;
        for (auto at = (std::max)(line, firstKept); at <= now; ++at)
        {
            text += at < m_goneAll ? m_gone[static_cast<size_t>(at - firstKept)] : Trimmed(m_grid[static_cast<size_t>(at - m_goneAll)]);
            text += L'\n';
        }
        auto end = text.find_last_not_of(L"\n ");
        text.erase(end == std::wstring::npos ? 0 : end + 1);
        // The end of it, from the start of a line.
        if (text.size() > MostOutput)
        {
            auto cut = text.find(L'\n', text.size() - MostOutput);
            text = L"…\n" + text.substr(cut == std::wstring::npos ? text.size() - MostOutput : cut + 1);
        }
        return text;
    }

    void Screen::Osc(std::wstring const& text)
    {
        std::wstring_view osc(text);
        if (osc.starts_with(L"133;"))
        {
            m_integrated = true;
            auto kind = osc.size() > 4 ? osc[4] : L'\0';
            if (kind == L'C')
            {
                // The command has been read and begins to run.
                Run run;
                run.Number = ++m_numbers;
                run.Command = std::exchange(m_command, {});
                run.Folder = m_folder;
                m_runs.push_back(std::move(run));
                if (m_runs.size() > MostRuns) m_runs.pop_front();
                m_runStart = LineNow();
                m_running = true;
            }
            else if (kind == L'D' && m_running)
            {
                m_running = false;
                // With its exit code after it; without, nothing ran (an empty line).
                if (osc.size() > 6 && osc[5] == L';' && !m_runs.empty())
                {
                    m_runs.back().Exit = _wtoi(text.c_str() + 6);
                    m_runs.back().Output = LinesFrom(m_runStart);
                }
                else if (!m_runs.empty()) m_runs.pop_back();
            }
            ++m_changes;
        }
        else if (osc.starts_with(L"633;E;")) m_command = Unescaped(osc.substr(6));
        else if (osc.starts_with(L"9;9;"))
        {
            auto folder = Unescaped(osc.substr(4));
            if (folder.size() >= 2 && folder.front() == L'"' && folder.back() == L'"') folder = folder.substr(1, folder.size() - 2);
            m_folder = folder;
        }
    }

    std::wstring Unescaped(std::wstring_view text)
    {
        auto hex = [](wchar_t c) { return c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1; };
        std::wstring plain;
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == L'\\' && i + 3 < text.size() && text[i + 1] == L'x' && hex(text[i + 2]) >= 0 && hex(text[i + 3]) >= 0)
            {
                plain.push_back(static_cast<wchar_t>(hex(text[i + 2]) * 16 + hex(text[i + 3])));
                i += 3;
            }
            else plain.push_back(text[i]);
        }
        return plain;
    }

    std::wstring Integration()
    {
        // As VS Code's shellIntegration.ps1, smaller; for Windows PowerShell
        // too, so [char]27 instead of `e. $? is to be read first of all.
        return LR"ps(try {
if (-not $Global:__AgenturMarks) {
$Global:__AgenturMarks = @{ Last = -1; Prompt = $function:prompt; Esc = [string][char]27; Bel = [string][char]7 }
function Global:__AgenturEscaped([string]$text) {
if (-not $text) { return '' }
$m = $Global:__AgenturMarks
$text.Replace('\', '\x5c').Replace(';', '\x3b').Replace("`n", '\x0a').Replace("`r", '\x0d').Replace($m.Bel, '\x07').Replace($m.Esc, '\x1b')
}
function Global:prompt {
$ok = $global:?
$code = $global:LASTEXITCODE
$m = $Global:__AgenturMarks
$e = $m.Esc; $b = $m.Bel
$last = Get-History -Count 1
$id = if ($last) { $last.Id } else { 0 }
$marks = ''
if ($m.Last -ge 0) {
if ($id -ne $m.Last) {
$exit = if ($ok) { 0 } elseif ($code -is [int] -and $code -ne 0) { $code } else { 1 }
$marks += "$e]133;D;$exit$b"
} else { $marks += "$e]133;D$b" }
}
$m.Last = $id
$marks += "$e]9;9;$(__AgenturEscaped $executionContext.SessionState.Path.CurrentLocation.ProviderPath)$b$e]133;A$b"
$text = if ($m.Prompt) { & $m.Prompt } else { "PS $($executionContext.SessionState.Path.CurrentLocation)$('>' * ($nestedPromptLevel + 1)) " }
$global:LASTEXITCODE = $code
"$marks$text$e]133;B$b"
}
if (Get-Command PSConsoleHostReadLine -ErrorAction SilentlyContinue) {
$Global:__AgenturMarks.ReadLine = $function:PSConsoleHostReadLine
function Global:PSConsoleHostReadLine {
$line = & $Global:__AgenturMarks.ReadLine
$m = $Global:__AgenturMarks
[Console]::Write("$($m.Esc)]633;E;$(__AgenturEscaped $line)$($m.Bel)$($m.Esc)]133;C$($m.Bel)")
$line
}
}
}
} catch { })ps";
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
                GoUp(std::move(m_grid.front()));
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
                GoUp(std::move(m_grid.front()));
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

    bool LooksLikeCommand(std::wstring const& text)
    {
        auto start = text.find_first_not_of(L" \t\r\n");
        if (start == std::wstring::npos) return false;
        auto end = text.find_last_not_of(L" \t\r\n");
        std::wstring_view line(text.data() + start, end - start + 1);
        if (line.front() == L'!') return line.size() > 1;
        // A question, or more than a line: words.
        if (line.back() == L'?' || line.find(L'\n') != std::wstring_view::npos) return false;

        std::vector<std::wstring> words;
        for (size_t at = 0; at < line.size();)
        {
            auto next = line.find(L' ', at);
            if (next == std::wstring_view::npos) next = line.size();
            if (next > at) words.emplace_back(line.substr(at, next - at));
            at = next + 1;
        }
        auto lower = [](std::wstring word) { for (auto& c : word) c = towlower(c); return word; };
        auto first = lower(words.front());
        // What only commands begin with: a path, a variable, a call, a script.
        if (std::wstring_view(L".\\/$&~[").find(first.front()) != std::wstring_view::npos) return true;
        if (first.find_first_of(L"\\/") != std::wstring::npos) return true;
        for (auto ending : { L".exe", L".ps1", L".cmd", L".bat", L".sh", L".py", L".js" })
            if (first.ends_with(ending)) return true;
        // Verb-Noun, as PowerShell's own: Get-ChildItem.
        auto dash = words.front().find(L'-');
        if (dash != std::wstring::npos && dash > 1 && dash + 1 < words.front().size() && iswupper(words.front()[0]) && iswupper(words.front()[dash + 1])) return true;

        static std::set<std::wstring> const programs{
            L"git", L"gh", L"npm", L"npx", L"pnpm", L"yarn", L"node", L"deno", L"bun", L"tsc", L"vite", L"python", L"python3", L"py", L"pip", L"pip3", L"uv",
            L"dotnet", L"msbuild", L"nuget", L"cargo", L"rustc", L"go", L"java", L"mvn", L"gradle", L"docker", L"kubectl", L"helm", L"az", L"aws", L"gcloud",
            L"winget", L"choco", L"scoop", L"code", L"cd", L"ls", L"dir", L"cat", L"type", L"echo", L"mkdir", L"md", L"rm", L"rmdir", L"del", L"copy", L"cp",
            L"mv", L"move", L"ren", L"cls", L"clear", L"pwd", L"where", L"which", L"curl", L"wget", L"ssh", L"scp", L"tar", L"make", L"cmake", L"ping",
            L"ipconfig", L"netstat", L"tasklist", L"taskkill", L"start", L"explorer", L"notepad", L"exit", L"claude", L"copilot", L"opencode", L"history" };
        if (!programs.contains(first)) return false;
        if (words.size() == 1) return true;
        // "git is broken", "start the server", "make it faster": a sentence.
        static std::set<std::wstring> const sentence{
            L"is", L"isn't", L"are", L"aren't", L"was", L"wasn't", L"does", L"doesn't", L"did", L"didn't", L"do", L"don't", L"won't", L"can't", L"cannot",
            L"should", L"would", L"could", L"will", L"can", L"the", L"a", L"an", L"my", L"our", L"your", L"this", L"that", L"these", L"those", L"it", L"its",
            L"me", L"us", L"them", L"please", L"up", L"again", L"for", L"to", L"with", L"why", L"how", L"what", L"and" };
        auto second = lower(words[1]);
        while (!second.empty() && (second.back() == L',' || second.back() == L'.')) second.pop_back();
        if (sentence.contains(second)) return false;
        // Words with commas, or ended as a sentence.
        if (words.size() > 3 && (line.find(L", ") != std::wstring_view::npos || line.back() == L'.')) return false;
        return true;
    }

    std::wstring Summary(std::deque<Run> const& runs, size_t most)
    {
        std::wstring text;
        for (size_t i = runs.size() > most ? runs.size() - most : 0; i < runs.size(); ++i)
        {
            auto const& run = runs[i];
            auto command = run.Command.substr(0, 300);
            std::replace(command.begin(), command.end(), L'\n', L' ');
            text += L"#" + std::to_wstring(run.Number) + L" " + (run.Exit ? L"exit " + std::to_wstring(*run.Exit) : std::wstring(L"runs")) +
                    (run.Folder.empty() ? std::wstring() : L" in " + run.Folder) + L": " + command + L"\n";
        }
        return text;
    }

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
            if (!each.Commands.empty()) one.Set(L"commands", each.Commands);
            if (!each.Conversation.empty()) one.Set(L"conversation", each.Conversation);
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
            Told one{ Json::TextOf(each, L"folder"), Json::TextOf(each, L"name"), Json::IsSet(each, L"busy"), Json::TextOf(each, L"took"), Json::TextOf(each, L"log"), Json::TextOf(each, L"commands"), Json::TextOf(each, L"conversation") };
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
