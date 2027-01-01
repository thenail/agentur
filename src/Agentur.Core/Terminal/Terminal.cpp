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
        while (m_sizes.size() > 1 && m_sizes[1].Place <= m_first) m_sizes.erase(m_sizes.begin());
    }

    void Kept::Size(int columns, int rows)
    {
        // Nothing was written at the one before.
        if (!m_sizes.empty() && m_sizes.back().Place == Whole()) m_sizes.pop_back();
        m_sizes.push_back({ Whole(), columns, rows });
    }

    std::vector<Kept::Piece> Kept::Pieces(unsigned long long place) const
    {
        std::vector<Piece> all;
        place = (std::max)(place, m_first);
        auto add = [&](unsigned long long from, unsigned long long to, int columns, int rows)
        {
            from = (std::max)(from, place);
            all.push_back({ columns, rows, to > from ? Json::FromUtf8(std::string_view(m_bytes).substr(static_cast<size_t>(from - m_first), static_cast<size_t>(to - from))) : std::wstring() });
        };
        auto begins = m_sizes.empty() ? Whole() : m_sizes.front().Place;
        if (begins > place) add(place, begins, 0, 0);
        for (size_t i = 0; i < m_sizes.size(); ++i)
        {
            auto last = i + 1 == m_sizes.size();
            auto to = last ? Whole() : m_sizes[i + 1].Place;
            if (last || to > place) add(m_sizes[i].Place, to, m_sizes[i].Columns, m_sizes[i].Rows);
        }
        return all;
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
        line.Set(m_column, c, m_look);
        ++m_column;
    }

    void Screen::Line::Set(size_t at, wchar_t c, unsigned short look)
    {
        if (size() <= at) resize(at + 1);
        Text[at] = c;
        Looks[at] = look;
    }

    void Screen::Line::Blank(size_t at, size_t count)
    {
        for (auto i = at; i < size() && i - at < count; ++i) Set(i, L' ', 0);
    }

    void Screen::Line::Erase(size_t at, size_t count)
    {
        if (at >= size()) return;
        count = (std::min)(count, size() - at);
        Text.erase(at, count);
        Looks.erase(Looks.begin() + at, Looks.begin() + at + count);
    }

    void Screen::Line::Insert(size_t at, size_t count)
    {
        if (at >= size()) return;
        Text.insert(at, count, L' ');
        Looks.insert(Looks.begin() + at, count, static_cast<unsigned short>(0));
    }

    Screen::Line Screen::Line::Trimmed() &&
    {
        auto end = size();
        while (end > 0 && Text[end - 1] == L' ' && !Looks[end - 1]) --end;
        resize(end);
        return std::move(*this);
    }

    void Screen::Dress(std::vector<int> const& numbers)
    {
        // Bold, faint, italic, underlined, blinking, turned about, hidden and
        // struck out are 1 to 9, and a bit each.
        for (size_t i = 0; i < numbers.size(); ++i)
        {
            auto n = numbers[i];
            if (n == 0)
            {
                m_marks = 0;
                m_ink.clear();
                m_paper.clear();
            }
            else if (n <= 9) m_marks |= 1u << n;
            else if (n == 22) m_marks &= ~(1u << 1 | 1u << 2);
            else if (n >= 23 && n <= 29) m_marks &= ~(1u << (n - 20));
            else if ((n >= 30 && n <= 37) || (n >= 90 && n <= 97)) m_ink = std::to_wstring(n);
            else if ((n >= 40 && n <= 47) || (n >= 100 && n <= 107)) m_paper = std::to_wstring(n);
            else if (n == 39) m_ink.clear();
            else if (n == 49) m_paper.clear();
            else if (n == 38 || n == 48)
            {
                // 38;5;n or 38;2;r;g;b.
                size_t more = i + 1 < numbers.size() ? (numbers[i + 1] == 5 ? 2 : numbers[i + 1] == 2 ? 4 : 0) : 0;
                if (!more || i + more >= numbers.size()) break;
                auto colour = std::to_wstring(n);
                for (size_t j = 1; j <= more; ++j) colour += L";" + std::to_wstring(numbers[i + j]);
                (n == 38 ? m_ink : m_paper) = colour;
                i += more;
            }
        }
        std::wstring look;
        auto add = [&](std::wstring const& part) { if (!part.empty()) look += (look.empty() ? L"" : L";") + part; };
        for (int n = 1; n <= 9; ++n)
            if (m_marks & 1u << n) add(std::to_wstring(n));
        add(m_ink);
        add(m_paper);
        auto [found, fresh] = m_lookOf.try_emplace(look, static_cast<unsigned short>(0));
        // A picture drawn in text has more colours than are counted; the rest go plain.
        if (fresh && m_looks.size() < 0xFFFF)
        {
            found->second = static_cast<unsigned short>(m_looks.size());
            m_looks.push_back(look);
        }
        else if (fresh)
        {
            m_lookOf.erase(found);
            m_look = 0;
            return;
        }
        m_look = found->second;
    }

    std::wstring Screen::Painted() const
    {
        std::vector<Line const*> all;
        for (auto const& each : m_gone) all.push_back(&each);
        for (auto const& each : m_grid) all.push_back(&each);
        if (Waits())
        {
            auto first = m_goneAll - m_gone.size(), at = LineNow() - (std::min)(LineNow(), m_promptLines);
            all.resize((std::min)(all.size(), static_cast<size_t>(at > first ? at - first : 0)));
        }
        std::wstring text;
        size_t empty = 0;
        for (auto each : all)
        {
            auto line = Line(*each).Trimmed();
            if (!line.size())
            {
                ++empty;
                continue;
            }
            for (; empty; --empty) text += L"\r\n";
            unsigned short look = 0;
            for (size_t i = 0; i < line.size(); ++i)
            {
                if (line.Looks[i] != look)
                {
                    look = line.Looks[i];
                    text += L"\x1b[0" + (look ? L";" + m_looks[look] : std::wstring()) + L"m";
                }
                text.push_back(line.Text[i]);
            }
            if (look) text += L"\x1b[0m";
            text += L"\r\n";
        }
        return text;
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

    void Screen::GoUp(Line line)
    {
        m_gone.push_back(std::move(line).Trimmed());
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
            text += at < m_goneAll ? Trimmed(m_gone[static_cast<size_t>(at - firstKept)].Text) : Trimmed(m_grid[static_cast<size_t>(at - m_goneAll)].Text);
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
            if (kind == L'A') m_promptAt = LineNow();
            // No prompt has more; it would be that the mark came too early.
            else if (kind == L'B' && !m_promptAgain) m_promptLines = LineNow() >= m_promptAt && LineNow() - m_promptAt <= 5 ? LineNow() - m_promptAt : 0;
            else if (kind == L'D') m_promptAgain = osc.size() == 5;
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
        else if (osc == L"633;AgenturDone") ++m_answers;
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
        // Folders in dir are in the accent's colour instead of on a block of
        // it, unless one's profile has another.
        return LR"ps(try {
$past = "$env:AGENTUR_TERMINAL.past"
if ($env:AGENTUR_TERMINAL -and [IO.File]::Exists($past)) {
# Gone before it is written: Agentur then shows its own no longer.
try { $was = [IO.File]::ReadAllText($past); [IO.File]::Delete($past); $Host.UI.Write($was) } catch { }
# Drawn before the marks of the prompt are told.
[Threading.Thread]::Sleep(60)
}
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
# Where it begins and how many rows it takes, for F12,g.
try {
$m.Left = [Console]::CursorLeft
$wide = [Math]::Max(1, [Console]::BufferWidth)
$lines = ([string]$text -replace "$e\[[\d;?]*[A-Za-z]", '' -replace "$e\][^$b$e]*($b|$e\\)", '') -split "`n"
$m.Rows = $lines.Count - 1
foreach ($each in $lines) { $m.Rows += [Math]::Floor([Math]::Max(0, $each.TrimEnd("`r").Length - 1) / $wide) }
} catch { $m.Left = 0; $m.Rows = 0 }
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
if ($PSStyle.FileInfo.Directory -eq "$([char]27)[44;1m") { $PSStyle.FileInfo.Directory = "$([char]27)[94;1m" }
$files = $env:AGENTUR_TERMINAL
Remove-Item Env:AGENTUR_TERMINAL -ErrorAction SilentlyContinue
if ($files -and (Get-Command Set-PSReadLineKeyHandler -ErrorAction SilentlyContinue)) {
$Global:__AgenturMarks.Files = $files
Set-PSReadLineKeyHandler -Chord 'F12,e' -BriefDescription AgenturComplete -Description 'Tab in the box of Agentur' -ScriptBlock {
$m = $Global:__AgenturMarks
$out = @{ token = ''; from = 0; length = 0; all = @() }
try {
$ask = [IO.File]::ReadAllText("$($m.Files).ask") | ConvertFrom-Json
$out.token = $ask.token
$c = TabExpansion2 -inputScript $ask.text -cursorColumn $ask.caret
$out.from = $c.ReplacementIndex; $out.length = $c.ReplacementLength
$out.all = @($c.CompletionMatches | Select-Object -First 100 | ForEach-Object { @{ text = $_.CompletionText; name = $_.ListItemText; kind = [string]$_.ResultType; about = $_.ToolTip } })
} catch { }
try { [IO.File]::WriteAllText("$($m.Files).done", (ConvertTo-Json $out -Compress -Depth 4)) } catch { }
[Console]::Write("$($m.Esc)]633;AgenturDone$($m.Bel)")
}
Set-PSReadLineKeyHandler -Chord 'F12,f' -BriefDescription AgenturRun -Description 'A command from the box of Agentur' -ScriptBlock {
$path = "$($Global:__AgenturMarks.Files).line"
$line = [IO.File]::ReadAllText($path)
[IO.File]::Delete($path)
[Microsoft.PowerShell.PSConsoleReadLine]::RevertLine()
[Microsoft.PowerShell.PSConsoleReadLine]::Insert($line)
[Microsoft.PowerShell.PSConsoleReadLine]::AcceptLine()
}
Set-PSReadLineKeyHandler -Chord 'F12,g' -BriefDescription AgenturSay -Description 'What is said to the agent of Agentur, and its answer' -ScriptBlock {
$m = $Global:__AgenturMarks
$path = "$($m.Files).say"
$text = [IO.File]::ReadAllText($path)
[IO.File]::Delete($path)
$left = [int]$m.Left
[Console]::SetCursorPosition($left, [Math]::Max(0, [Console]::CursorTop - [int]$m.Rows))
$Host.UI.Write("$($m.Esc)[J$(if ($left) { "`r`n" })$text")
[Microsoft.PowerShell.PSConsoleReadLine]::InvokePrompt($null, [Console]::CursorTop)
}
$names = @(Get-Alias | ForEach-Object { $_.Name }) + @(Get-ChildItem function: | Where-Object { $_.Name -notlike '__Agentur*' } | ForEach-Object { $_.Name })
[IO.File]::WriteAllText("$files.shell", (ConvertTo-Json @{ history = [string](Get-PSReadLineOption).HistorySavePath; names = $names } -Compress))
}
}
} catch { })ps";
    }

    void Screen::Escape(wchar_t final, std::wstring const& parameters)
    {
        // Modes and the like, such as ?25l for the cursor: nothing that is shown.
        if (!parameters.empty() && (parameters[0] == L'?' || parameters[0] == L'>' || parameters[0] == L'='))
        {
            // But for the second screen, which programs such as editors have.
            if (parameters == L"?1049" || parameters == L"?1047" || parameters == L"?47") m_alternate = final == L'h';
            return;
        }
        auto numbers = Numbers(parameters);
        int rows = static_cast<int>(m_grid.size());
        int n = (std::max)(numbers[0], 1);
        auto row = [&](int to) { m_row = std::clamp(to, 0, rows - 1); };
        auto& line = Row();
        switch (final)
        {
        case L'm': Dress(numbers); break;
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
            else if (numbers[0] == 1) line.Blank(0, m_column + 1);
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
            line.Blank(m_column, n);
            break;
        case L'P':
            line.Erase(m_column, n);
            break;
        case L'@':
            line.Insert(m_column, n);
            break;
        case L'L':
            for (int i = 0; i < n && m_row < rows; ++i)
            {
                m_grid.insert(m_grid.begin() + m_row, Line());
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
                m_grid.insert(m_grid.begin(), Line());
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
            // Those below the cursor go first, as in xterm.js. Only then do lines go up
            // out of the screen: the console draws again what still fits, and it would
            // be there twice.
            if (static_cast<int>(m_grid.size()) > m_row + 1) m_grid.pop_back();
            else
            {
                GoUp(std::move(m_grid.front()));
                m_grid.erase(m_grid.begin());
                --m_row;
            }
        }
        while (static_cast<int>(m_grid.size()) < rows) m_grid.emplace_back();
        ++m_changes;
    }

    std::wstring Screen::Text(size_t count) const
    {
        std::vector<std::wstring> all;
        for (auto const& each : m_gone) all.push_back(Trimmed(each.Text));
        for (auto const& each : m_grid) all.push_back(Trimmed(each.Text));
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

    std::wstring KeysPath(std::wstring const& data) { return data + L"\\terminal-keys"; }

    bool IsAnswer(std::string_view typed)
    {
        // ESC [ numbers c, R, n, I or O; or a string, such as a colour.
        if (typed.size() < 3 || typed[0] != '\x1b') return false;
        if (typed[1] == ']' || typed[1] == 'P') return true;
        return typed[1] == '[' && std::string_view("cRnIO").find(typed.back()) != std::string_view::npos &&
               typed.substr(2, typed.size() - 3).find_first_not_of("?>;0123456789") == std::string_view::npos;
    }

    bool LooksLikeCommand(std::wstring const& text, std::function<bool(std::wstring const&)> const& known)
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
        // A range of PowerShell's, alone or with what is done with each: 1..10 | % { $_ * 2 }.
        if (auto dots = first.find(L".."); dots != std::wstring::npos && dots > 0 && dots + 2 < first.size() && first.find_first_not_of(L"0123456789") == dots &&
            first.find_first_not_of(L"0123456789", dots + 2) == std::wstring::npos && (words.size() == 1 || words[1].front() == L'|')) return true;
        // What only commands begin with: a path, a variable, a call, a script.
        if (std::wstring_view(L".\\/$&~[").find(first.front()) != std::wstring_view::npos) return true;
        if (first.find_first_of(L"\\/") != std::wstring::npos) return true;
        for (auto ending : { L".exe", L".ps1", L".cmd", L".bat", L".sh", L".py", L".js" })
            if (first.ends_with(ending)) return true;
        // Verb-Noun, as PowerShell's own: Get-ChildItem.
        auto dash = words.front().find(L'-');
        if (dash != std::wstring::npos && dash > 1 && dash + 1 < words.front().size() && iswupper(words.front()[0]) && iswupper(words.front()[dash + 1])) return true;

        // The same in lower case, as many type it; not "re-run the tests".
        static std::set<std::wstring> const verbs{ L"get", L"set", L"new", L"remove", L"start", L"stop", L"test", L"invoke", L"import", L"export", L"install", L"update",
                                                   L"select", L"where", L"foreach", L"write", L"out", L"add", L"clear", L"copy", L"move", L"rename", L"resolve", L"measure" };
        if (dash != std::wstring::npos && verbs.contains(first.substr(0, dash)) && known && known(first)) return true;
        // Things only commands have: a pipe, a flag, a path, a variable, quotes for a name.
        auto rest = line.substr((std::min)(line.size(), words.front().size()));
        bool plainly = line.find(L" | ") != std::wstring_view::npos || rest.find(L" -") != std::wstring_view::npos || rest.find(L" /") != std::wstring_view::npos ||
                       rest.find_first_of(L"\\$*{}=>") != std::wstring_view::npos;
        if (!plainly && words.size() < 4)
            for (size_t i = 1; i < words.size(); ++i)
                if (auto dot = words[i].find(L'.'); words[i] == L"." || words[i] == L".." || (dot != std::wstring::npos && dot + 1 < words[i].size())) plainly = true;

        static std::set<std::wstring> const programs{
            L"git", L"gh", L"npm", L"npx", L"pnpm", L"yarn", L"node", L"deno", L"bun", L"tsc", L"vite", L"python", L"python3", L"py", L"pip", L"pip3", L"uv",
            L"dotnet", L"msbuild", L"nuget", L"cargo", L"rustc", L"java", L"mvn", L"gradle", L"docker", L"kubectl", L"helm", L"az", L"aws", L"gcloud",
            L"winget", L"choco", L"scoop", L"cd", L"ls", L"dir", L"cat", L"echo", L"mkdir", L"md", L"rm", L"rmdir", L"del", L"cp",
            L"mv", L"ren", L"cls", L"pwd", L"curl", L"wget", L"ssh", L"scp", L"tar", L"cmake", L"ping",
            L"ipconfig", L"netstat", L"tasklist", L"taskkill", L"chdir", L"erase", L"rd", L"pushd", L"popd", L"ver", L"vol", L"assoc", L"ftype", L"mklink",
            L"xcopy", L"robocopy", L"attrib", L"tree", L"findstr", L"systeminfo", L"whoami", L"hostname", L"tracert", L"nslookup", L"netsh", L"net",
            L"schtasks", L"chkdsk", L"sfc", L"shutdown", L"explorer", L"notepad", L"claude", L"copilot", L"opencode" };
        // Names that begin a sentence as well: "find files that are big".
        static std::set<std::wstring> const both{
            L"go", L"code", L"type", L"copy", L"move", L"clear", L"where", L"which", L"make", L"start", L"exit", L"history", L"find", L"sort", L"select",
            L"compare", L"measure", L"group", L"diff", L"write", L"kill", L"set", L"help", L"more", L"print", L"replace", L"change", L"convert", L"label",
            L"expand", L"compact", L"choice", L"query", L"reset", L"timeout", L"clip", L"sleep", L"tee", L"man", L"mount", L"while", L"if", L"for", L"foreach",
            L"function", L"pause", L"prompt", L"import", L"test", L"install", L"run", L"open", L"show", L"check", L"fix", L"at", L"fc", L"write", L"link", L"route",
            L"do", L"is", L"why", L"how", L"what", L"can", L"please", L"hi", L"hello", L"yes", L"no", L"ok", L"thanks", L"continue", L"stop", L"h", L"r",
            L"date", L"time", L"path", L"call", L"rename" };
        if (both.contains(first))
        {
            if (plainly) return true;
            // "if (", "foreach ("; "go build", "make clean", "clear".
            if ((first == L"if" || first == L"for" || first == L"foreach" || first == L"while") && words.size() > 1) return words[1].front() == L'(';
            static std::set<std::wstring> const alone{ L"clear", L"exit", L"history", L"help", L"make", L"code", L"pause", L"date", L"time", L"path", L"set" };
            if (words.size() == 1) return alone.contains(first);
            static std::set<std::wstring> const go{ L"build", L"run", L"test", L"mod", L"get", L"install", L"vet", L"fmt", L"generate", L"version", L"env", L"work" };
            if (first == L"go") return go.contains(lower(words[1]));
            static std::set<std::wstring> const two{ L"make", L"start", L"type", L"where", L"which", L"help", L"kill", L"man", L"sleep", L"set", L"call" };
            // find "some words" in.txt
            if (first == L"find" && words.size() > 2 && words[1].front() == L'"') return true;
            // "copy old new", but not "copy all files" or "move this up".
            static std::set<std::wstring> const three{ L"copy", L"move", L"rename" };
            static std::set<std::wstring> const loose{ L"all", L"every", L"everything", L"file", L"files", L"folder", L"folders", L"here", L"there", L"into", L"in", L"from", L"on",
                                                       L"to", L"up", L"down", L"it", L"them", L"this", L"that", L"back", L"over", L"out" };
            bool names = words.size() == 3 && three.contains(first) && !loose.contains(lower(words[1])) && !loose.contains(lower(words[2]));
            if (!names && (words.size() != 2 || !two.contains(first))) return false;
        }
        else if (!programs.contains(first) && !(known && known(first))) return plainly && line.find(L" | ") != std::wstring_view::npos;
        if (words.size() == 1) return true;
        if (plainly && words.size() < 4) return true;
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

    namespace
    {
        /// Without the spaces around it; a part of the text it is given.
        std::wstring_view Inside(std::wstring_view text)
        {
            auto from = text.find_first_not_of(L" \t\r\n");
            if (from == std::wstring_view::npos) return {};
            return text.substr(from, text.find_last_not_of(L" \t\r\n") - from + 1);
        }

        /// Its first word, in lower case, without what stands right after it: "dir/s".
        std::wstring NameIn(std::wstring_view line)
        {
            std::wstring name(line.substr(0, line.find_first_of(L" \t/|&<>")));
            for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
            return name;
        }

        /// As a string of PowerShell's in which nothing is replaced.
        std::wstring Quoted(std::wstring_view text)
        {
            std::wstring quoted = L"'";
            for (auto c : text)
            {
                quoted += c;
                if (c == L'\'') quoted += c;
            }
            return quoted + L"'";
        }

        /// %NAME%, as the Command Prompt has its variables.
        bool HasVariable(std::wstring_view text)
        {
            auto from = text.find(L'%');
            if (from == std::wstring_view::npos) return false;
            auto to = text.find(L'%', from + 1);
            return to != std::wstring_view::npos && to > from + 1 && text.substr(from, to - from).find(L' ') == std::wstring_view::npos;
        }

        /// The same with its variables, for PowerShell.
        std::wstring Filled(std::wstring_view text)
        {
            return HasVariable(text) ? L"([Environment]::ExpandEnvironmentVariables(" + Quoted(text) + L"))" : Quoted(text);
        }

        /// "/s" or "/a:h", but not a path such as "/usr/bin".
        bool HasSwitch(std::wstring_view line)
        {
            for (size_t at = line.find(L'/'); at != std::wstring_view::npos; at = line.find(L'/', at + 1))
            {
                auto word = line.substr(at + 1, line.find_first_of(L" \t|&", at) == std::wstring_view::npos ? std::wstring_view::npos : line.find_first_of(L" \t|&", at) - at - 1);
                bool begins = at && (line[at - 1] == L' ' || line.substr(0, at).find(L' ') == std::wstring_view::npos);
                if (begins && !word.empty() && (iswalpha(word.front()) || word.front() == L'?' || word.front() == L'-') && word.find(L'\\') == std::wstring_view::npos)
                {
                    // Several in one, "/s/b", are switches too; "/usr/bin" is not.
                    auto next = word.find(L'/');
                    if (next == std::wstring_view::npos || next <= 2) return true;
                }
            }
            return false;
        }
    }

    bool RunsAnywhere(std::wstring const& text)
    {
        static std::set<std::wstring> const names{
            L"dir", L"copy", L"move", L"del", L"erase", L"ren", L"rename", L"rd", L"rmdir", L"md", L"mkdir", L"type", L"ver", L"vol", L"assoc", L"ftype", L"mklink", L"date", L"time",
            L"path", L"xcopy", L"robocopy", L"attrib", L"tree", L"find", L"findstr", L"fc", L"where", L"systeminfo", L"whoami", L"hostname", L"tasklist", L"taskkill",
            L"ipconfig", L"netstat", L"ping", L"tracert", L"nslookup", L"echo" };
        return names.contains(NameIn(Inside(text))) && LooksLikeCommand(text);
    }

    std::wstring ForPowerShell(std::wstring const& text)
    {
        auto line = Inside(text);
        // What is written for PowerShell, or of several lines, is for it.
        if (line.empty() || line.find_first_of(L"$`\n\r") != std::wstring_view::npos) return text;
        auto name = NameIn(line);
        // Between two commands there, but a part of the value in "set PATH=a;b".
        if (name != L"set" && line.find(L';') != std::wstring_view::npos) return text;
        auto rest = Inside(line.substr(name.size()));
        bool switches = HasSwitch(line), variable = HasVariable(rest), alone = line.find_first_of(L"|&<>") == std::wstring_view::npos;

        if (name == L"cd" || name == L"chdir")
        {
            bool drive = rest.size() > 2 && rest[0] == L'/' && towlower(rest[1]) == L'd' && rest[2] == L' ';
            if (!alone || (!drive && !variable)) return text;
            if (drive) rest = Inside(rest.substr(3));
            if (rest.size() > 1 && rest.front() == L'"' && rest.back() == L'"') rest = rest.substr(1, rest.size() - 2);
            return L"cd " + Filled(rest);
        }
        if (name == L"set" && rest.starts_with(L"/") && alone) return L"cmd /c " + Quoted(line);
        if (name == L"set")
        {
            if (rest.size() > 1 && rest.front() == L'"' && rest.back() == L'"') rest = rest.substr(1, rest.size() - 2);
            auto equals = rest.find(L'=');
            if (equals == std::wstring_view::npos) return rest.find(L' ') == std::wstring_view::npos && !rest.starts_with(L"-") && alone ? L"cmd /c " + (rest.empty() ? std::wstring(L"set") : Quoted(L"set " + std::wstring(rest))) : text;
            auto variableName = rest.substr(0, equals);
            if (!equals || !alone || !std::all_of(variableName.begin(), variableName.end(), [](wchar_t c) { return iswalnum(c) || c == L'_'; })) return text;
            return L"$env:" + std::wstring(variableName) + L" = " + Filled(rest.substr(equals + 1));
        }

        // Those that PowerShell has not, and those it has with other switches.
        static std::set<std::wstring> const only{ L"ver", L"vol", L"assoc", L"ftype", L"mklink", L"path", L"rename", L"time", L"call", L"verify" };
        static std::set<std::wstring> const both{ L"dir", L"copy", L"move", L"del", L"erase", L"ren", L"rd", L"rmdir", L"md", L"mkdir", L"type", L"start", L"echo", L"date" };
        bool goes = only.contains(name) || (both.contains(name) && ((switches && name != L"echo") || variable)) || (name == L"find" && line.find(L'"') != std::wstring_view::npos);
        if (!goes) return text;
        // Into a pipe only with what cmd has at its other end.
        static std::set<std::wstring> const filters{ L"find", L"findstr", L"more", L"sort", L"clip" };
        for (auto at = line.find(L'|'); at != std::wstring_view::npos; at = line.find(L'|', at + 1))
            if (!filters.contains(NameIn(Inside(line.substr(at + 1))))) return text;
        // Alone it would ask for a new time.
        if (name == L"time" && rest.empty()) return L"cmd /c time /t";
        return L"cmd /c " + (line == name ? std::wstring(line) : Quoted(line));
    }

    std::vector<std::wstring> HistoryOf(std::wstring_view file, size_t most)
    {
        std::vector<std::wstring> all;
        std::wstring command;
        for (size_t at = 0; at < file.size();)
        {
            auto end = (std::min)(file.find(L'\n', at), file.size());
            auto line = file.substr(at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == L'\r') line.remove_suffix(1);
            if (!line.empty() && line.back() == L'`')
            {
                command += std::wstring(line.substr(0, line.size() - 1)) + L"\n";
                continue;
            }
            command += line;
            if (!command.empty()) all.push_back(std::move(command));
            command.clear();
        }
        std::set<std::wstring> seen;
        std::vector<std::wstring> kept;
        for (auto each = all.rbegin(); each != all.rend() && kept.size() < most; ++each)
            if (seen.insert(*each).second) kept.push_back(std::move(*each));
        std::reverse(kept.begin(), kept.end());
        return kept;
    }

    std::wstring Suggestion(std::vector<std::wstring> const& history, std::wstring_view written)
    {
        if (written.empty()) return {};
        for (auto each = history.rbegin(); each != history.rend(); ++each)
            if (each->size() > written.size() && _wcsnicmp(each->c_str(), std::wstring(written).c_str(), written.size()) == 0) return *each;
        return {};
    }

    bool WentWrong(int exit)
    {
        return exit != 0 && exit != static_cast<int>(0xC000013A) && exit != 130;
    }

    std::wstring ShortCommand(std::wstring const& command)
    {
        // The first of several that names something: "cd web; npm start".
        std::vector<std::wstring> parts(1);
        wchar_t quote = 0;
        for (auto c : command)
        {
            if (quote) quote = c == quote ? L'\0' : quote;
            else if (c == L'"' || c == L'\'') quote = c;
            else if (c == L';' || c == L'&' || c == L'|' || c == L'\n')
            {
                // What follows a pipe is of the same.
                if (c == L'|') break;
                parts.emplace_back();
                continue;
            }
            parts.back() += c;
        }
        static std::set<std::wstring> const quiet{
            L"dir", L"ls", L"cd", L"chdir", L"pushd", L"popd", L"cls", L"clear", L"echo", L"type", L"cat", L"pwd", L"ver", L"vol", L"set", L"path", L"date", L"time", L"tree", L"exit",
            L"copy", L"move", L"del", L"erase", L"ren", L"rename", L"rd", L"rmdir", L"md", L"mkdir", L"rm", L"cp", L"mv", L"where", L"which", L"whoami", L"hostname", L"history", L"help", L"cmd",
            L"if", L"for", L"foreach", L"while", L"try", L"function", L"param", L"return" };
        for (auto const& part : parts)
        {
            std::wstring name;
            bool flag = false;
            for (size_t at = 0; at < part.size();)
            {
                auto from = part.find_first_not_of(L" \t\r", at);
                if (from == std::wstring::npos) break;
                auto end = (std::min)(part.find_first_of(L" \t\r", from), part.size());
                auto word = part.substr(from, end - from);
                at = end;
                if (name.empty())
                {
                    if (word.front() == L'"' || word.front() == L'\'')
                    {
                        // A program whose path has spaces.
                        auto close = part.find(word.front(), from + 1);
                        if (close == std::wstring::npos) break;
                        word = part.substr(from + 1, close - from - 1);
                        at = close + 1;
                    }
                    if (word.empty() || std::wstring_view(L"$@({[!#").find(word.front()) != std::wstring_view::npos) break;
                    if (auto slash = word.find_last_of(L"\\/"); slash != std::wstring::npos) word.erase(0, slash + 1);
                    auto lower = word;
                    for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
                    for (auto ending : { L".exe", L".cmd", L".bat" })
                        if (lower.ends_with(ending)) word.resize(word.size() - 4), lower.resize(lower.size() - 4);
                    auto dash = word.find(L'-');
                    bool cmdlet = dash != std::wstring::npos && dash && dash + 1 < word.size() && iswupper(word[0]) && iswupper(word[dash + 1]);
                    if (word.empty() || cmdlet || quiet.contains(lower)) break;
                    name = word;
                    continue;
                }
                // A script or words of their own say too much.
                if (std::wstring_view(L"\"'$@({<>").find(word.front()) != std::wstring_view::npos) break;
                if (word.front() == L'-' || (word.front() == L'/' && word.size() < 4))
                {
                    flag = true;
                    continue;
                }
                // The number of a flag: "-n 7".
                if (std::exchange(flag, false) && std::all_of(word.begin(), word.end(), iswdigit)) continue;
                if (name.size() + 1 + word.size() > 32) break;
                name += L" " + word;
            }
            if (!name.empty()) return name.size() > 40 ? name.substr(0, 39) + L"…" : name;
        }
        return {};
    }

    std::wstring Address(std::wstring const& output)
    {
        for (std::wstring_view host : { L"localhost:", L"127.0.0.1:", L"0.0.0.0:", L"[::]:" })
            for (auto at = output.find(host); at != std::wstring::npos; at = output.find(host, at + 1))
            {
                auto from = at + host.size(), end = from;
                while (end < output.size() && iswdigit(output[end])) ++end;
                if (end > from && end - from <= 5) return L":" + output.substr(from, end - from);
            }
        return {};
    }

    std::wstring TitleOf(std::deque<Run> const& runs, std::wstring const& address, std::wstring const& asked)
    {
        for (auto run = runs.rbegin(); run != runs.rend(); ++run)
            if (auto name = ShortCommand(run->Command); !name.empty()) return !run->Exit && !address.empty() ? name + L" " + address : name;
        auto words = asked.substr(0, asked.find_first_of(L"\r\n"));
        return words.size() > 40 ? words.substr(0, 39) + L"…" : words;
    }

    std::wstring Spoken(std::wstring const& text, std::wstring const& agent)
    {
        bool user = agent.empty();
        // So much of the user's words that they are known again, and all of an
        // answer but a very long one.
        size_t const most = user ? 400 : 4000, rows = user ? 5 : 60;
        std::wstring shown;
        size_t count = 0, used = 0;
        for (size_t at = 0; at < text.size();)
        {
            auto end = (std::min)(text.find(L'\n', at), text.size());
            auto line = text.substr(at, end - at);
            at = end + 1;
            if (!user) line = Said(line, most);
            // Nothing in it is to be taken as an escape.
            std::erase_if(line, [](wchar_t c) { return (c < 0x20 && c != L'\t') || (c >= 0x7F && c < 0xA0); });
            if (line.find_first_not_of(L" \t") == std::wstring::npos) continue;
            bool cut = count == rows || used >= most;
            if (!cut && used + line.size() > most) line = line.substr(0, most - used) + L"…";
            used += line.size();
            if (user) shown += count ? L"\x1b[1;38;2;255;255;255;105m   " : L"\x1b[1;38;2;255;255;255;105m \u203a ";
            else shown += L"\x1b[95m\u258c\x1b[0m " + (count ? std::wstring() : L"\x1b[1;95m" + agent + L"\x1b[0m  ") + L"\x1b[95m";
            shown += (cut ? std::wstring(L"…") : line) + (user ? L" \x1b[0m" : L"\x1b[0m") + L"\r\n";
            if (cut) break;
            ++count;
        }
        return shown;
    }

    std::wstring Said(std::wstring const& markdown, size_t most)
    {
        std::wstring text;
        bool begins = true;
        for (size_t i = 0; i < markdown.size(); ++i)
        {
            auto c = markdown[i];
            if (c == L'\n' || c == L'\r')
            {
                begins = true;
                continue;
            }
            if (begins && (c == L' ' || c == L'\t' || c == L'#' || c == L'>')) continue;
            if (begins && !text.empty()) text += L' ';
            begins = false;
            if (c == L'`' || (c == L'*' && i + 1 < markdown.size() && markdown[i + 1] == L'*') || (c == L'*' && i && markdown[i - 1] == L'*')) continue;
            // Of a link its words.
            if (c == L'[')
                if (auto end = markdown.find(L"](", i); end != std::wstring::npos && markdown.find(L'\n', i) > end)
                    if (auto close = markdown.find(L')', end); close != std::wstring::npos)
                    {
                        text += markdown.substr(i + 1, end - i - 1);
                        i = close;
                        continue;
                    }
            text += c;
        }
        while (!text.empty() && text.back() == L' ') text.pop_back();
        if (text.size() > most)
        {
            text.resize(IS_HIGH_SURROGATE(text[most - 2]) ? most - 2 : most - 1);
            text += L'\x2026';
        }
        return text;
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
            if (!each.Title.empty()) one.Set(L"title", each.Title);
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
            Told one{ Json::TextOf(each, L"folder"), Json::TextOf(each, L"name"), Json::IsSet(each, L"busy"), Json::TextOf(each, L"took"), Json::TextOf(each, L"log"), Json::TextOf(each, L"commands"), Json::TextOf(each, L"conversation"), Json::TextOf(each, L"title") };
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
