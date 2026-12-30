#include "pch.h"
#include "Tasks/Backlog.h"
#include "Json.h"
#include "Lines.h"
#include "Times.h"
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace Agentur::Core::Tasks
{
    namespace
    {
        namespace fs = std::filesystem;

        /// More than any task that a person wrote.
        constexpr long long Largest = 1024 * 1024;
        constexpr size_t MostFiles = 5000;

        std::wstring_view Trimmed(std::wstring_view text)
        {
            auto from = text.find_first_not_of(L" \t\r\n");
            if (from == std::wstring_view::npos) return {};
            return text.substr(from, text.find_last_not_of(L" \t\r\n") - from + 1);
        }

        bool Same(std::wstring_view a, std::wstring_view b)
        {
            return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
        }

        std::vector<std::wstring_view> LinesOf(std::wstring_view text)
        {
            std::vector<std::wstring_view> lines;
            while (!text.empty())
            {
                auto end = text.find(L'\n');
                auto line = text.substr(0, end);
                if (line.ends_with(L'\r')) line.remove_suffix(1);
                lines.push_back(line);
                text = end == std::wstring_view::npos ? std::wstring_view() : text.substr(end + 1);
            }
            return lines;
        }

        /// The part of YAML that such files are written in: names on the
        /// left, and texts, numbers and lists of them.
        struct Field
        {
            /// What stands after the colon, and the lines under it.
            std::wstring_view First;
            std::vector<std::wstring_view> Under;
        };

        struct Fields
        {
            std::map<std::wstring, Field, std::less<>> All;
            bool Understood{ true };

            Field const* Find(std::wstring_view name) const
            {
                auto there = All.find(name);
                return there == All.end() ? nullptr : &there->second;
            }
        };

        Fields FieldsOf(std::vector<std::wstring_view> const& lines)
        {
            Fields fields;
            Field* last = nullptr;
            for (auto line : lines)
            {
                auto text = Trimmed(line);
                bool inside = line.starts_with(L' ') || line.starts_with(L'\t') || text == L"-" || text.starts_with(L"- ");
                if (text.empty() || inside)
                {
                    if (last) last->Under.push_back(line);
                    else if (!text.empty()) fields.Understood = false;
                    continue;
                }
                if (text.starts_with(L'#')) continue;
                auto colon = line.find(L':');
                // Such as the marks of a merge that is not finished.
                if (colon == std::wstring_view::npos || (colon + 1 < line.size() && line[colon + 1] != L' ' && line[colon + 1] != L'\t'))
                {
                    fields.Understood = false;
                    continue;
                }
                last = &fields.All[std::wstring(Trimmed(line.substr(0, colon)))];
                *last = { Trimmed(line.substr(colon + 1)), {} };
            }
            return fields;
        }

        /// Reads a text in quotes from its first one, and moves past it.
        std::wstring Quoted(std::wstring_view& text)
        {
            auto quote = text.front();
            std::wstring out;
            size_t i = 1;
            for (; i < text.size(); ++i)
            {
                auto c = text[i];
                if (c == quote)
                {
                    if (quote != L'\'' || i + 1 >= text.size() || text[i + 1] != L'\'') break;
                    ++i;
                }
                else if (c == L'\\' && quote == L'"' && i + 1 < text.size())
                {
                    c = text[++i];
                    if (c == L'n' || c == L't' || c == L'r') c = L' ';
                    else if ((c == L'u' && i + 4 < text.size()) || (c == L'x' && i + 2 < text.size()))
                    {
                        auto count = c == L'u' ? 4 : 2;
                        c = static_cast<wchar_t>(wcstoul(std::wstring(text.substr(i + 1, count)).c_str(), nullptr, 16));
                        i += count;
                    }
                }
                out += c;
            }
            text.remove_prefix((std::min)(text.size(), i + 1));
            return out;
        }

        std::wstring_view WithoutRemark(std::wstring_view text)
        {
            for (auto at = text.find(L'#'); at != std::wstring_view::npos; at = text.find(L'#', at + 1))
                if (!at || text[at - 1] == L' ' || text[at - 1] == L'\t') return Trimmed(text.substr(0, at));
            return Trimmed(text);
        }

        /// All of it on one line: a title is one, however it is written.
        std::wstring Whole(Field const& field)
        {
            std::wstring whole(field.First);
            for (auto line : field.Under)
                if (auto more = Trimmed(line); !more.empty()) whole += (whole.empty() ? L"" : L" ") + std::wstring(more);
            return whole;
        }

        std::wstring TextOf(Field const* field)
        {
            if (!field) return {};
            if (field->First.starts_with(L'>') || field->First.starts_with(L'|')) return Whole({ {}, field->Under });
            auto whole = Whole(*field);
            std::wstring_view text = whole;
            if (text.starts_with(L'\'') || text.starts_with(L'"')) return std::wstring(Trimmed(Quoted(text)));
            text = WithoutRemark(text);
            return text == L"~" || text == L"null" ? std::wstring() : std::wstring(text);
        }

        std::vector<std::wstring> ListOf(Field const* field)
        {
            std::vector<std::wstring> list;
            if (!field) return list;
            if (field->First.empty())
            {
                for (auto line : field->Under)
                    if (auto item = Trimmed(line); item.starts_with(L"- "))
                    {
                        item = Trimmed(item.substr(2));
                        list.push_back(item.starts_with(L'\'') || item.starts_with(L'"') ? Quoted(item) : std::wstring(WithoutRemark(item)));
                    }
                return list;
            }
            auto whole = Whole(*field);
            std::wstring_view text = whole;
            if (!text.starts_with(L'['))
            {
                if (auto one = TextOf(field); !one.empty()) list.push_back(one);
                return list;
            }
            text.remove_prefix(1);
            for (;;)
            {
                text = text.substr((std::min)(text.size(), text.find_first_not_of(L" ,\t")));
                if (text.empty() || text.front() == L']') return list;
                if (text.front() == L'\'' || text.front() == L'"')
                {
                    list.push_back(Quoted(text));
                    continue;
                }
                auto end = (std::min)(text.size(), text.find_first_of(L",]"));
                list.emplace_back(Trimmed(text.substr(0, end)));
                text.remove_prefix(end);
            }
        }

        /// What stands between two of Backlog.md's marks, or else under the
        /// heading, to the next one.
        std::wstring_view Section(std::wstring_view body, std::wstring const& mark, std::wstring_view heading)
        {
            auto begin = L"<!-- " + mark + L":BEGIN -->";
            if (auto from = body.find(begin); from != std::wstring_view::npos)
            {
                from += begin.size();
                return body.substr(from, body.find(L"<!-- " + mark + L":END -->", from) - from);
            }
            size_t from = std::wstring_view::npos;
            for (size_t at = 0; at < body.size();)
            {
                auto end = (std::min)(body.size(), body.find(L'\n', at));
                auto line = body.substr(at, end - at);
                if (line.starts_with(L"## "))
                {
                    if (from != std::wstring_view::npos) return body.substr(from, at - from);
                    if (Same(Trimmed(line.substr(3)), heading)) from = (std::min)(body.size(), end + 1);
                }
                at = end + 1;
            }
            return from == std::wstring_view::npos ? std::wstring_view() : body.substr(from);
        }

        std::vector<Criterion> CriteriaIn(std::wstring_view section)
        {
            std::vector<Criterion> all;
            for (auto line : LinesOf(section))
            {
                line = Trimmed(line);
                if (line.size() < 6 || (line[0] != L'-' && line[0] != L'*') || line.substr(1, 2) != L" [" || line[4] != L']') continue;
                auto text = Trimmed(line.substr(5));
                // "#1", by which the agent knows it.
                if (text.starts_with(L'#'))
                    if (auto end = text.find_first_not_of(L"0123456789", 1); end > 1 && end != std::wstring_view::npos && text[end] == L' ') text = Trimmed(text.substr(end));
                all.push_back({ std::wstring(text), line[3] == L'x' || line[3] == L'X' });
            }
            return all;
        }

        std::optional<std::string> ReadAll(fs::path const& path)
        {
            std::ifstream in(path, std::ios::binary);
            if (!in) return std::nullopt;
            std::string text(std::istreambuf_iterator<char>(in), {});
            if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
            return text;
        }

        /// Where the project's settings are, and what a folder in them that
        /// says nothing else means.
        std::optional<std::pair<fs::path, std::wstring>> SettingsFile(fs::path const& project)
        {
            std::error_code none;
            for (auto [file, folder] : { std::pair{ L"backlog.config.yml", L"backlog" }, { L"backlog\\config.yml", L"backlog" }, { L".backlog\\config.yml", L".backlog" } })
                if (fs::is_regular_file(project / file, none)) return std::pair{ project / file, std::wstring(folder) };
            return std::nullopt;
        }

        /// A folder outside the project is somebody else's.
        std::optional<fs::path> Inside(fs::path const& project, std::wstring const& folder)
        {
            std::error_code failed;
            auto top = fs::weakly_canonical(project, failed);
            if (failed) return std::nullopt;
            auto there = fs::weakly_canonical(project / folder, failed);
            if (failed) return std::nullopt;
            auto at = there.begin();
            for (auto const& part : top)
                if (at == there.end() || !Same(part.native(), (at++)->native())) return std::nullopt;
            return there;
        }
    }

    Task ReadTask(std::string_view utf8, std::wstring const& file)
    {
        Task task;
        task.File = file;
        auto text = Json::FromUtf8(utf8);
        // A file that Git checked out on Windows has "\r\n"; what is taken
        // from it whole, such as the description, would keep the "\r".
        for (auto at = text.find(L"\r\n"); at != std::wstring::npos; at = text.find(L"\r\n", at)) text.erase(at, 1);
        std::wstring_view rest = text;
        std::vector<std::wstring_view> top;
        bool closed = false;
        for (bool first = true; !rest.empty() && !closed; first = false)
        {
            auto end = (std::min)(rest.size(), rest.find(L'\n'));
            auto line = rest.substr(0, end);
            if (line.ends_with(L'\r')) line.remove_suffix(1);
            rest.remove_prefix((std::min)(rest.size(), end + 1));
            if (first && line != L"---") return task;
            if (first) continue;
            if (line == L"---") closed = true;
            else top.push_back(line);
        }
        auto fields = FieldsOf(top);
        task.Id = TextOf(fields.Find(L"id"));
        task.Title = TextOf(fields.Find(L"title"));
        if (!closed || !fields.Understood || task.Id.empty() || task.Title.empty())
        {
            Task unknown;
            unknown.File = file;
            return unknown;
        }
        task.Understood = true;
        task.Status = TextOf(fields.Find(L"status"));
        task.Priority = TextOf(fields.Find(L"priority"));
        task.DependsOn = ListOf(fields.Find(L"dependencies"));
        std::wstring since;
        if (auto changed = fields.Find(L"field_updated_at"))
            for (auto line : changed->Under)
                if (auto text = Trimmed(line); text.starts_with(L"status:"))
                {
                    Field const status{ Trimmed(text.substr(7)), {} };
                    since = TextOf(&status);
                }
        // Older ones only have the last change of all.
        for (auto name : { L"updated_date", L"created_date" })
            if (since.empty()) since = TextOf(fields.Find(name));
        if (!since.empty()) task.Since = Time::Parse(since);
        task.Milestone = TextOf(fields.Find(L"milestone"));
        if (auto ordinal = TextOf(fields.Find(L"ordinal")); !ordinal.empty())
        {
            wchar_t* end{};
            auto number = wcstod(ordinal.c_str(), &end);
            if (!*end) task.Ordinal = number;
        }
        task.Description = std::wstring(Trimmed(Section(rest, L"SECTION:DESCRIPTION", L"Description")));
        task.Criteria = CriteriaIn(Section(rest, L"AC", L"Acceptance Criteria"));
        return task;
    }

    Settings ReadSettings(std::string_view utf8)
    {
        Settings settings;
        auto text = Json::FromUtf8(utf8);
        auto fields = FieldsOf(LinesOf(text));
        settings.Folder = TextOf(fields.Find(L"backlog_directory"));
        if (auto statuses = ListOf(fields.Find(L"statuses")); !statuses.empty()) settings.Statuses = statuses;
        return settings;
    }

    bool Board::IsDone(Task const& task) const { return task.Completed || (!Statuses.empty() && Same(task.Status, Statuses.back())); }

    bool Board::IsAtWork(Task const& task) const
    {
        if (!task.Understood || IsDone(task)) return false;
        for (size_t i = 1; i + 1 < Statuses.size(); ++i)
            if (Same(task.Status, Statuses[i])) return true;
        return false;
    }

    Task const* Board::Find(std::wstring_view id) const
    {
        for (auto const& each : Tasks)
            if (each.Understood && Same(each.Id, id)) return &each;
        return nullptr;
    }

    std::vector<Task const*> Board::WaitsFor(Task const& task) const
    {
        std::vector<Task const*> all;
        for (auto const& id : task.DependsOn)
            if (auto other = Find(id); other && !IsDone(*other)) all.push_back(other);
        return all;
    }

    std::optional<Board> Reader::Read(std::wstring const& project)
    {
        auto file = SettingsFile(project);
        if (!file)
        {
            m_known.erase(project);
            return std::nullopt;
        }
        auto settings = ReadSettings(ReadAll(file->first).value_or(std::string()));
        auto folder = Inside(project, settings.Folder.empty() ? file->second : settings.Folder);
        if (!folder) return std::nullopt;

        Board board;
        board.Statuses = settings.Statuses;
        auto& known = m_known[project];
        std::map<std::wstring, Known> now;
        for (auto name : { L"tasks", L"completed", L"milestones", L"archive\\milestones" })
        {
            std::error_code failed;
            for (fs::directory_iterator each(*folder / name, failed), end; !failed && each != end && now.size() < MostFiles; each.increment(failed))
            {
                std::error_code none;
                auto path = each->path();
                if (!Same(path.extension().native(), L".md") || !each->is_regular_file(none)) continue;
                Known one;
                one.Size = static_cast<long long>(each->file_size(none));
                one.Time = each->last_write_time(none).time_since_epoch().count();
                auto was = known.find(path.native());
                if (was != known.end() && was->second.Time == one.Time && was->second.Size == one.Size) one = std::move(was->second);
                else
                {
                    auto text = one.Size > Largest ? std::nullopt : ReadAll(path);
                    ++m_opened;
                    if (text) one.Is = ReadTask(*text, path.native());
                    else one.Is.File = path.native();
                    one.Is.Completed = *name == L'c';
                }
                now.emplace(path.native(), std::move(one));
            }
        }
        known = std::move(now);
        auto isTask = [&](fs::path const& path) { return path.parent_path() == *folder / L"tasks" || path.parent_path() == *folder / L"completed"; };
        for (auto const& [path, one] : known)
            if (isTask(path)) board.Tasks.push_back(one.Is);
            else if (one.Is.Understood) board.Milestones.push_back(one.Is);
        return board;
    }
}
