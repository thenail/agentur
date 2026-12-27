#include "pch.h"
#include "Agents/Claude/Transcript.h"
#include "Times.h"
#include <algorithm>

namespace Agentur::Core::Agents::Claude::Transcript
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        std::unique_ptr<Session> Empty()
        {
            return std::make_unique<Session>([](std::string const&) { return false; });
        }

        constexpr long long Ends = 64 * 1024;
        constexpr long long Chunk = 1024 * 1024;
        /// A page is not looked further back for than this, once it has
        /// something to show.
        constexpr long long Far = 48 * Chunk;

        class File
        {
        public:
            explicit File(std::wstring const& path)
                : m_handle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, 0, nullptr))
            {
            }
            ~File()
            {
                if (m_handle != INVALID_HANDLE_VALUE) CloseHandle(m_handle);
            }
            File(File const&) = delete;
            File& operator=(File const&) = delete;

            long long Size() const
            {
                LARGE_INTEGER size{};
                return m_handle != INVALID_HANDLE_VALUE && GetFileSizeEx(m_handle, &size) ? size.QuadPart : 0;
            }
            std::string Read(long long from, long long to) const
            {
                std::string bytes;
                if (to <= from || m_handle == INVALID_HANDLE_VALUE) return bytes;
                bytes.resize(static_cast<size_t>(to - from));
                LARGE_INTEGER at{};
                at.QuadPart = from;
                size_t have = 0;
                if (SetFilePointerEx(m_handle, at, nullptr, FILE_BEGIN))
                    while (have < bytes.size())
                    {
                        DWORD read = 0;
                        auto want = static_cast<DWORD>((std::min)(bytes.size() - have, size_t{ 16 * 1024 * 1024 }));
                        if (!ReadFile(m_handle, bytes.data() + have, want, &read, nullptr) || !read) break;
                        have += read;
                    }
                bytes.resize(have);
                return bytes;
            }

        private:
            HANDLE m_handle;
        };

        bool Has(std::string_view line, std::string_view what) { return line.find(what) != std::string_view::npos; }

        /// Whether a line can be part of the conversation. Most of a file is
        /// other things, some of them megabytes long, and looking for a few
        /// letters is a hundred times faster than reading a line as JSON.
        bool MayMatter(std::string_view line)
        {
            return Has(line, "\"type\":\"assistant\"") || Has(line, "\"type\":\"user\"") || Has(line, "\"queued_command\"") ||
                   Has(line, "\"compact_boundary\"");
        }

        std::optional<Value> Record(std::string_view line)
        {
            if (!MayMatter(line)) return std::nullopt;
            auto record = Json::Parse(Json::FromUtf8(line));
            if (!record || record->GetKind() != Value::Kind::Object) return std::nullopt;
            auto type = TextOf(*record, L"type");
            if (type != L"assistant" && type != L"user" && type != L"system" && type != L"attachment") return std::nullopt;
            return record;
        }

        /// Whole lines from the end and backwards, each with its place, until
        /// each says no.
        void Backwards(File const& file, long long from, long long end, std::function<bool(std::string_view, long long)> const& each)
        {
            long long chunk = Chunk;
            while (end > from)
            {
                auto start = (std::max)(from, end - chunk);
                auto bytes = file.Read(start, end);
                if (bytes.empty()) return;
                size_t first = 0;
                if (start > from)
                {
                    first = bytes.find('\n');
                    // The line is longer than that: all of it, once.
                    if (first == std::string::npos || first + 1 >= bytes.size())
                    {
                        chunk *= 4;
                        continue;
                    }
                    ++first;
                }
                chunk = Chunk;
                size_t stop = bytes.size();
                while (stop > first)
                {
                    auto last = stop - (bytes[stop - 1] == '\n' ? 1 : 0);
                    auto before = last > first ? bytes.rfind('\n', last - 1) : std::string::npos;
                    auto begin = before == std::string::npos || before + 1 < first ? first : before + 1;
                    if (last > begin && !each(std::string_view(bytes).substr(begin, last - begin), start + static_cast<long long>(begin))) return;
                    stop = begin;
                }
                end = start + static_cast<long long>(first);
            }
        }

        /// What was written, when a person did it.
        std::wstring Written(Value const& record)
        {
            auto session = Empty();
            session->Replay(record, 0);
            for (auto const& item : session->Items())
                if (item.Kind == Chat::Kind::User) return item.Text;
            return {};
        }

        bool IsWritten(Value const& record)
        {
            if (TextOf(record, L"type") != L"user" || Json::IsSet(record, L"isMeta") || Json::IsSet(record, L"isCompactSummary")) return false;
            auto inner = record.Find(L"message");
            auto content = inner ? inner->Find(L"content") : nullptr;
            if (!content) return false;
            if (content->AsString()) return true;
            return std::any_of(content->Items().begin(), content->Items().end(), [](auto const& b) { return TextOf(b, L"type") == L"text"; });
        }

        std::wstring OneLine(std::wstring const& text)
        {
            constexpr size_t most = 80;
            auto line = text.substr(0, text.find_first_of(L"\r\n"));
            if (line.size() <= most) return line;
            auto cut = line.find_last_of(L' ', most);
            return line.substr(0, cut == std::wstring::npos || cut < most / 2 ? most : cut) + L"\x2026";
        }
    }

    long long SizeOf(std::wstring const& path)
    {
        WIN32_FILE_ATTRIBUTE_DATA about{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &about)) return 0;
        return static_cast<long long>(about.nFileSizeHigh) << 32 | about.nFileSizeLow;
    }

    std::optional<Summary> Summarize(std::wstring const& path)
    {
        File file(path);
        auto size = file.Size();
        if (!size) return std::nullopt;

        Summary summary;
        auto name = path.substr(path.find_last_of(L'\\') + 1);
        summary.SessionId = name.substr(0, name.rfind(L'.'));
        std::wstring first;
        bool talk = false, titled = false, usage = false;

        auto look = [&](std::string_view line, bool fromEnd)
        {
            if (Has(line, "\"type\":\"ai-title\"") || Has(line, "\"type\":\"custom-title\""))
            {
                auto record = Json::Parse(Json::FromUtf8(line));
                if (!record || (titled && fromEnd)) return;
                auto own = TextOf(*record, L"customTitle");
                auto title = own.empty() ? TextOf(*record, L"aiTitle") : own;
                if (!title.empty())
                {
                    summary.Title = title;
                    summary.Titled = true;
                    titled = fromEnd;
                }
                return;
            }
            auto record = Record(line);
            if (!record || Json::IsSet(*record, L"isSidechain")) return;
            if (summary.Folder.empty()) summary.Folder = TextOf(*record, L"cwd");
            auto time = Time::Parse(TextOf(*record, L"timestamp"));
            summary.Time = (std::max)(summary.Time, time);
            auto type = TextOf(*record, L"type");
            if (type == L"assistant" || IsWritten(*record)) talk = true;
            if (!fromEnd && first.empty() && IsWritten(*record)) first = Written(*record);
            if (fromEnd && type == L"assistant" && !usage)
                if (auto message = record->Find(L"message"))
                    if (auto figures = message->Find(L"usage"))
                    {
                        summary.Context.Model = TextOf(*message, L"model");
                        summary.Context.Take(*figures, time);
                        usage = summary.Context.Used > 0;
                    }
        };

        auto head = file.Read(0, (std::min)(size, Ends));
        for (size_t at = 0; at < head.size();)
        {
            auto end = head.find('\n', at);
            // Cut off: it may still be whole, if it is all there is.
            if (end == std::string::npos && size > Ends) break;
            if (end == std::string::npos) end = head.size();
            look(std::string_view(head).substr(at, end - at), false);
            at = end + 1;
        }
        // A picture first of all can fill the head on its own.
        if (first.empty() && size > Ends)
        {
            auto more = file.Read(0, (std::min)(size, 4 * Chunk));
            int lines = 0;
            for (size_t at = 0; at < more.size() && first.empty() && lines < 60; ++lines)
            {
                auto end = more.find('\n', at);
                if (end == std::string::npos) break;
                look(std::string_view(more).substr(at, end - at), false);
                at = end + 1;
            }
        }
        auto tail = file.Read((std::max)(0LL, size - Ends), size);
        for (size_t stop = tail.size(); stop > 0;)
        {
            auto last = tail[stop - 1] == '\n' ? stop - 1 : stop;
            auto before = last ? tail.rfind('\n', last - 1) : std::string::npos;
            if (before == std::string::npos && size > Ends) break;
            auto begin = before == std::string::npos ? 0 : before + 1;
            if (last > begin) look(std::string_view(tail).substr(begin, last - begin), true);
            stop = begin;
        }

        if (!talk || summary.Folder.empty()) return std::nullopt;
        if (summary.Title.empty()) summary.Title = OneLine(first);
        return summary;
    }

    Page Before(std::wstring const& path, long long end, int count)
    {
        File file(path);
        end = (std::min)(end, file.Size());
        std::vector<std::pair<Value, long long>> records;
        int found = 0;
        long long from = 0;
        bool more = false;
        Backwards(file, 0, end, [&](std::string_view line, long long at)
        {
            from = at;
            auto record = Record(line);
            if (!record)
            {
                more = found && end - at > Far;
                return !more;
            }
            bool begins = IsWritten(*record);
            auto inner = record->Find(L"message");
            auto content = inner ? inner->Find(L"content") : nullptr;
            if (begins) ++found;
            else if (content && TextOf(*record, L"type") == L"assistant") found += static_cast<int>(content->Items().size());
            records.emplace_back(std::move(*record), at);
            more = (found >= count && begins) || found >= 4 * count || (found && end - at > Far);
            return !more;
        });

        Page page{ Empty(), more ? from : 0, end };
        for (auto record = records.rbegin(); record != records.rend(); ++record) page.Session->Replay(record->first, record->second);
        page.Session->TakeChanged();
        return page;
    }

    long long Read(std::wstring const& path, long long from, long long to, Session& session, int count, std::wstring const& step)
    {
        File file(path);
        to = (std::min)(to, file.Size());
        auto had = session.Items().size();
        long long chunk = Chunk;
        while (from < to)
        {
            auto bytes = file.Read(from, (std::min)(to, from + chunk));
            auto last = bytes.rfind('\n');
            if (last == std::string::npos)
            {
                if (from + chunk >= to) return from;
                chunk *= 4;
                continue;
            }
            chunk = Chunk;
            for (size_t at = 0; at <= last;)
            {
                auto end = bytes.find('\n', at);
                if (auto record = Record(std::string_view(bytes).substr(at, end - at)))
                {
                    auto place = from + static_cast<long long>(at);
                    step.empty() ? session.Replay(*record, place) : session.ReplayStep(*record, place, step);
                }
                at = end + 1;
                if (count && session.Items().size() - had >= static_cast<size_t>(count)) return from + static_cast<long long>(at);
            }
            from += static_cast<long long>(last) + 1;
        }
        return from;
    }

    std::vector<Chat::Item> Steps(std::wstring const& path, std::wstring const& call)
    {
        if (call.empty() || !path.ends_with(L".jsonl")) return {};
        // Beside each sub-agent's file is a small one that names the call.
        auto folder = path.substr(0, path.size() - 6) + L"\\subagents\\";
        std::wstring_view about = L".meta.json";
        std::wstring found;
        WIN32_FIND_DATAW each{};
        auto search = FindFirstFileW((folder + L"agent-*" + std::wstring(about)).c_str(), &each);
        if (search == INVALID_HANDLE_VALUE) return {};
        do
        {
            std::wstring name(each.cFileName);
            if (!name.ends_with(about)) continue;
            auto text = File(folder + name).Read(0, Ends);
            if (!Has(text, Json::ToUtf8(call))) continue;
            if (auto told = Json::Parse(Json::FromUtf8(text)); told && TextOf(*told, L"toolUseId") == call) found = folder + name.substr(0, name.size() - about.size()) + L".jsonl";
        } while (found.empty() && FindNextFileW(search, &each));
        FindClose(search);
        if (found.empty()) return {};
        auto session = Empty();
        Read(found, 0, SizeOf(found), *session, 0, call);
        auto items = session->Items();
        std::erase_if(items, [](auto const& item) { return item.Removed || item.Kind == Chat::Kind::Todo; });
        return items;
    }

    void Words(std::wstring const& path, long long from, long long to, size_t most, std::function<bool(Said const&, bool file)> const& each)
    {
        File file(path);
        size_t read = 0;
        Backwards(file, from, (std::min)(to, file.Size()), [&](std::string_view line, long long at)
        {
            auto record = Record(line);
            if (!record) return each({ at, 0, {} }, false);
            auto session = Empty();
            session->Replay(*record, at);
            for (auto const& item : session->Items())
            {
                bool change = item.Kind == Chat::Kind::Activity &&
                              (item.Name == L"Edit" || item.Name == L"Write" || item.Name == L"MultiEdit" || item.Name == L"NotebookEdit");
                if (!change && item.Kind != Chat::Kind::User && item.Kind != Chat::Kind::Answer) continue;
                auto text = change ? TextOf(item.Input, item.Name == L"NotebookEdit" ? L"notebook_path" : L"file_path") : Chat::WithoutNotes(item.Text);
                if (text.empty()) continue;
                read += text.size();
                if (!each({ at, item.Started, std::move(text) }, change)) return false;
            }
            return read < most;
        });
    }

    long long Replies(std::wstring const& path, long long from, std::function<void(Usage::Reply)> const& each)
    {
        File file(path);
        auto size = file.Size();
        // Written anew since.
        if (from > size) from = 0;
        std::string bytes;
        size_t end = std::string::npos;
        for (long long chunk = 8 * Chunk; from < size; chunk *= 4)
        {
            bytes = file.Read(from, (std::min)(size, from + chunk));
            end = bytes.rfind('\n');
            if (end != std::string::npos || from + chunk >= size) break;
        }
        if (end == std::string::npos) return from;
        for (size_t at = 0; at <= end;)
        {
            auto stop = bytes.find('\n', at);
            auto line = std::string_view(bytes).substr(at, stop - at);
            at = stop + 1;
            if (!Has(line, "\"type\":\"assistant\"") || !Has(line, "\"usage\"")) continue;
            auto record = Json::Parse(Json::FromUtf8(line));
            auto inner = record && TextOf(*record, L"type") == L"assistant" ? record->Find(L"message") : nullptr;
            auto usage = inner ? inner->Find(L"usage") : nullptr;
            if (!usage) continue;
            auto number = [&](wchar_t const* name)
            {
                auto value = usage->Find(name);
                return value ? value->AsNumber().value_or(0) : 0;
            };
            Usage::Reply reply{ TextOf(*inner, L"id"), Time::Parse(TextOf(*record, L"timestamp")), TextOf(*inner, L"model"), TextOf(*record, L"effort"),
                                number(L"input_tokens"), number(L"cache_creation_input_tokens"), number(L"cache_read_input_tokens"), number(L"output_tokens") };
            // Those that Claude Code made itself took nothing.
            if (!reply.Id.empty() && reply.Fresh + reply.Kept + reply.Cached + reply.Output > 0) each(std::move(reply));
        }
        return from + static_cast<long long>(end) + 1;
    }

    std::optional<Running> ParseRunning(std::string_view contents)
    {
        auto about = Json::Parse(Json::FromUtf8(contents));
        if (!about) return std::nullopt;
        auto process = about->Find(L"pid");
        Running running{ static_cast<unsigned long>(process ? process->AsNumber().value_or(0) : 0), TextOf(*about, L"sessionId") };
        if (!running.Process || running.SessionId.empty()) return std::nullopt;
        return running;
    }

    std::wstring ProjectOf(std::wstring const& folder)
    {
        auto at = folder.find(L"\\.claude\\worktrees\\");
        return at == std::wstring::npos ? folder : folder.substr(0, at);
    }
}
