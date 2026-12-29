#include "pch.h"
#include "Serve/Serve.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace Agentur::Core::Serve
{
    using Json::TextOf;
    using Json::Value;
    namespace fs = std::filesystem;

    namespace
    {
        /// The trailing spaces off, and the rest on one line.
        std::wstring Tidy(std::wstring text, size_t most)
        {
            for (auto& c : text)
                if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
            auto first = text.find_first_not_of(L' ');
            if (first == std::wstring::npos) return {};
            text = text.substr(first, text.find_last_not_of(L' ') - first + 1);
            return text.substr(0, most);
        }

        bool Same(std::wstring const& a, std::wstring const& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

        std::optional<std::wstring> ReadText(fs::path const& path)
        {
            std::error_code failed;
            auto size = fs::file_size(path, failed);
            if (failed || size > 1024 * 1024) return std::nullopt;
            std::ifstream file(path, std::ios::binary);
            if (!file) return std::nullopt;
            std::string bytes(std::istreambuf_iterator<char>(file), {});
            // Without the mark that some editors put first.
            if (bytes.starts_with("\xEF\xBB\xBF")) bytes.erase(0, 3);
            return Json::FromUtf8(bytes);
        }

        /// How the folder's packages are installed, from the lock file there.
        std::wstring RunScript(fs::path const& folder, std::wstring const& script)
        {
            std::error_code failed;
            auto has = [&](wchar_t const* name) { return fs::exists(folder / name, failed); };
            if (has(L"pnpm-lock.yaml")) return L"pnpm " + script;
            if (has(L"yarn.lock")) return L"yarn " + script;
            if (has(L"bun.lockb") || has(L"bun.lock")) return L"bun run " + script;
            return L"npm run " + script;
        }

        /// A line's text as bytes become it: UTF-8, or else the console's.
        std::wstring Decode(std::string_view bytes)
        {
            if (bytes.empty()) return {};
            auto size = static_cast<int>(bytes.size());
            int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), size, nullptr, 0);
            UINT page = CP_UTF8;
            if (length <= 0)
            {
                page = GetOEMCP();
                length = MultiByteToWideChar(page, 0, bytes.data(), size, nullptr, 0);
            }
            if (length <= 0) return {};
            std::wstring text(length, L'\0');
            MultiByteToWideChar(page, page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, bytes.data(), size, text.data(), length);
            return text;
        }

        /// Without a character that is not whole yet at the end.
        std::string_view Whole(std::string_view bytes)
        {
            size_t back = 0;
            while (back < bytes.size() && back < 4 && (static_cast<unsigned char>(bytes[bytes.size() - 1 - back]) & 0xC0) == 0x80) ++back;
            if (back < bytes.size())
            {
                auto lead = static_cast<unsigned char>(bytes[bytes.size() - 1 - back]);
                size_t wants = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                if (wants > back + 1) return bytes.substr(0, bytes.size() - 1 - back);
            }
            return bytes;
        }
    }

    Value ToJson(std::vector<Server> const& servers)
    {
        auto all = Value::MakeArray();
        for (auto const& each : servers)
        {
            auto one = Value::MakeObject();
            one.Set(L"name", each.Name);
            one.Set(L"command", each.Command);
            all.Append(one);
        }
        return all;
    }

    std::vector<Server> FromJson(Value const* value)
    {
        std::vector<Server> servers;
        if (!value) return servers;
        for (auto const& each : value->Items())
        {
            Server one{ Tidy(TextOf(each, L"name"), MostName), Tidy(TextOf(each, L"command"), MostCommand) };
            if (one.Name.empty() || one.Command.empty() || servers.size() >= Most) continue;
            if (std::any_of(servers.begin(), servers.end(), [&](auto const& other) { return Same(other.Name, one.Name); })) continue;
            servers.push_back(std::move(one));
        }
        return servers;
    }

    std::wstring Join(std::vector<Server> const& servers) { return servers.empty() ? std::wstring() : Json::WriteCompact(ToJson(servers)); }

    std::vector<Server> Split(std::wstring const& text)
    {
        if (text.empty()) return {};
        auto parsed = Json::Parse(text);
        return parsed ? FromJson(&*parsed) : std::vector<Server>{};
    }

    std::wstring IdOf(long long project, std::wstring const& name) { return L"s" + std::to_wstring(project) + L":" + name; }

    std::optional<std::pair<long long, std::wstring>> FromId(std::wstring const& id)
    {
        auto colon = id.find(L':');
        if (id.size() < 4 || id[0] != L's' || colon == std::wstring::npos || colon < 2 || colon + 1 >= id.size()) return std::nullopt;
        for (size_t i = 1; i < colon; ++i)
            if (!iswdigit(id[i])) return std::nullopt;
        return std::pair{ _wtoi64(id.c_str() + 1), id.substr(colon + 1) };
    }

    std::wstring FreeName(std::vector<Server> const& there, std::wstring const& wanted)
    {
        auto base = Tidy(wanted, MostName - 3);
        if (base.empty()) base = L"server";
        auto taken = [&](std::wstring const& name) { return std::any_of(there.begin(), there.end(), [&](auto const& each) { return Same(each.Name, name); }); };
        if (!taken(base)) return base;
        for (int n = 2;; ++n)
            if (auto name = base + L" " + std::to_wstring(n); !taken(name)) return name;
    }

    std::wstring WithoutComments(std::wstring_view text)
    {
        std::wstring out;
        out.reserve(text.size());
        bool quoted = false;
        for (size_t i = 0; i < text.size(); ++i)
        {
            wchar_t c = text[i];
            if (quoted)
            {
                out.push_back(c);
                if (c == L'\\' && i + 1 < text.size()) out.push_back(text[++i]);
                else if (c == L'"') quoted = false;
                continue;
            }
            if (c == L'"') quoted = true;
            else if (c == L'/' && i + 1 < text.size() && text[i + 1] == L'/')
            {
                while (i < text.size() && text[i] != L'\n') ++i;
                out.push_back(L'\n');
                continue;
            }
            else if (c == L'/' && i + 1 < text.size() && text[i + 1] == L'*')
            {
                auto end = text.find(L"*/", i + 2);
                i = end == std::wstring_view::npos ? text.size() : end + 1;
                out.push_back(L' ');
                continue;
            }
            else if (c == L']' || c == L'}')
            {
                // A comma just before it, as VS Code allows.
                auto last = out.find_last_not_of(L" \t\r\n");
                if (last != std::wstring::npos && out[last] == L',') out.erase(last, 1);
            }
            out.push_back(c);
        }
        return out;
    }

    std::vector<Server> Suggest(std::wstring const& folder, std::vector<Server> const& there)
    {
        std::vector<Server> found;
        auto add = [&](std::wstring name, std::wstring command)
        {
            name = Tidy(name, MostName);
            command = Tidy(command, MostCommand);
            if (name.empty() || command.empty()) return;
            auto known = [&](auto const& each) { return Same(each.Command, command); };
            if (std::any_of(found.begin(), found.end(), known) || std::any_of(there.begin(), there.end(), known)) return;
            found.push_back({ name, command });
        };
        fs::path place(folder);
        if (auto text = ReadText(place / L"package.json"))
            if (auto parsed = Json::Parse(*text))
                if (auto scripts = parsed->Find(L"scripts"))
                    for (auto name : { L"dev", L"start", L"serve", L"watch", L"preview" })
                        if (auto script = scripts->Find(name); script && script->AsString()) add(name, RunScript(place, name));
        if (auto text = ReadText(place / L".vscode" / L"tasks.json"))
            if (auto parsed = Json::Parse(WithoutComments(*text)))
                if (auto tasks = parsed->Find(L"tasks"))
                    for (auto const& task : tasks->Items())
                    {
                        if (!Json::IsSet(task, L"isBackground")) continue;
                        auto type = TextOf(task, L"type");
                        auto label = TextOf(task, L"label");
                        if (type == L"npm")
                        {
                            auto script = TextOf(task, L"script");
                            if (!script.empty()) add(label.empty() ? script : label, RunScript(place, script));
                            continue;
                        }
                        auto command = TextOf(task, L"command");
                        if (command.empty() || (type != L"shell" && type != L"process")) continue;
                        if (auto arguments = task.Find(L"args"))
                            for (auto const& each : arguments->Items())
                                if (auto argument = each.AsString())
                                    command += L" " + (argument->find(L' ') == std::wstring::npos ? *argument : L"\"" + *argument + L"\"");
                        // What VS Code fills in is not known here.
                        if (command.find(L"${") != std::wstring::npos) continue;
                        auto cwd = task.Find(L"options") ? TextOf(*task.Find(L"options"), L"cwd") : std::wstring();
                        if (!cwd.empty())
                        {
                            constexpr std::wstring_view root = L"${workspaceFolder}";
                            if (!cwd.starts_with(root)) continue;
                            auto sub = cwd.substr(root.size());
                            while (!sub.empty() && (sub.front() == L'/' || sub.front() == L'\\')) sub.erase(0, 1);
                            if (sub.find(L"${") != std::wstring::npos) continue;
                            if (!sub.empty()) command = L"cd /d \"" + sub + L"\" && " + command;
                        }
                        add(label.empty() ? command : label, command);
                    }
        if (found.size() > 8) found.resize(8);
        return found;
    }

    std::wstring FindUrl(std::wstring_view text)
    {
        for (size_t from = 0;;)
        {
            auto at = text.find(L"http", from);
            if (at == std::wstring_view::npos) return {};
            from = at + 4;
            auto rest = text.substr(at);
            size_t scheme = rest.starts_with(L"http://") ? 7 : rest.starts_with(L"https://") ? 8 : 0;
            if (!scheme) continue;
            auto end = rest.find_first_of(L" \t\"'<>`", scheme);
            auto url = std::wstring(rest.substr(0, end));
            while (!url.empty() && wcschr(L".,;:)]}", url.back())) url.pop_back();
            auto hostEnd = url.find_first_of(L"/?#", scheme);
            auto host = url.substr(scheme, hostEnd == std::wstring::npos ? std::wstring::npos : hostEnd - scheme);
            // [::1]:5173 has colons of its own.
            auto close = host.starts_with(L"[") ? host.find(L']') : std::wstring::npos;
            auto colon = close != std::wstring::npos ? (close + 1 < host.size() ? close + 1 : std::wstring::npos) : host.rfind(L':');
            auto name = colon == std::wstring::npos ? host : host.substr(0, colon);
            auto port = colon == std::wstring::npos ? std::wstring() : host.substr(colon);
            for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
            bool local = name == L"localhost" || name == L"127.0.0.1" || name == L"[::1]";
            bool any = name == L"0.0.0.0" || name == L"[::]";
            if (!local && !any) continue;
            if (any) name = L"localhost";
            auto path = hostEnd == std::wstring::npos ? std::wstring(L"/") : url.substr(hostEnd);
            return url.substr(0, scheme) + name + port + path;
        }
    }

    std::wstring StatePath(std::wstring const& data) { return data + L"\\servers.json"; }
    std::wstring LogFolder(std::wstring const& data) { return data + L"\\server-output"; }
    std::wstring RequestPath(std::wstring const& data) { return data + L"\\server-requests"; }

    std::string Write(std::vector<Told> const& all)
    {
        auto list = Value::MakeArray();
        for (auto const& each : all)
        {
            auto one = Value::MakeObject();
            one.Set(L"folder", each.Folder);
            one.Set(L"name", each.Name);
            one.Set(L"command", each.Command);
            one.Set(L"state", each.State);
            one.Set(L"url", each.Url);
            one.Set(L"code", static_cast<double>(each.Code));
            one.Set(L"starts", static_cast<double>(each.Starts));
            one.Set(L"log", each.Log);
            list.Append(one);
        }
        auto whole = Value::MakeObject();
        whole.Set(L"servers", list);
        return Json::ToUtf8(Json::Write(whole));
    }

    std::vector<Told> Read(std::wstring const& path)
    {
        std::vector<Told> all;
        auto text = ReadText(path);
        auto parsed = text ? Json::Parse(*text) : std::nullopt;
        auto list = parsed ? parsed->Find(L"servers") : nullptr;
        if (!list) return all;
        auto number = [](Value const& each, wchar_t const* name)
        {
            auto value = each.Find(name);
            return value ? static_cast<long long>(value->AsNumber().value_or(0)) : 0;
        };
        for (auto const& each : list->Items())
        {
            Told one{ TextOf(each, L"folder"), TextOf(each, L"name"), TextOf(each, L"command"), TextOf(each, L"state"), TextOf(each, L"url"),
                      number(each, L"code"), number(each, L"starts"), TextOf(each, L"log") };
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

    std::vector<Told> In(std::vector<Told> const& all, std::wstring const& folder)
    {
        auto plain = [](std::wstring text)
        {
            for (auto& c : text) c = c == L'/' ? L'\\' : static_cast<wchar_t>(towlower(c));
            while (text.size() > 3 && text.back() == L'\\') text.pop_back();
            return text;
        };
        std::vector<Told> found;
        for (auto const& each : all)
            if (plain(each.Folder) == plain(folder)) found.push_back(each);
        return found;
    }

    bool Leave(std::wstring const& inbox, Request const& request)
    {
        static std::atomic<int> counted{ 0 };
        std::error_code failed;
        fs::create_directories(inbox, failed);
        auto name = std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counted);
        auto one = Value::MakeObject();
        one.Set(L"folder", request.Folder);
        one.Set(L"name", request.Name);
        one.Set(L"what", request.What);
        if (!request.Command.empty()) one.Set(L"command", request.Command);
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
                found.push_back({ each->path().filename().wstring(), { TextOf(*parsed, L"folder"), TextOf(*parsed, L"name"), TextOf(*parsed, L"what"), TextOf(*parsed, L"command") } });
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

    std::wstring Line::Plain() const
    {
        std::wstring text;
        for (auto const& part : Parts) text += part.Text;
        return text;
    }

    Value Line::ToJson() const
    {
        if (Parts.empty()) return std::wstring();
        if (Parts.size() == 1 && Parts[0].Look.empty()) return Parts[0].Text;
        auto all = Value::MakeArray();
        for (auto const& part : Parts)
        {
            auto one = Value::MakeArray();
            one.Append(part.Text);
            one.Append(part.Look);
            all.Append(one);
        }
        return all;
    }

    std::wstring Output::Look::Text() const
    {
        std::wstring text;
        auto add = [&](std::wstring const& one) { text += (text.empty() ? L"" : L" ") + one; };
        if (Colour >= 0) add(L"f" + std::to_wstring(Colour));
        if (Ground >= 0) add(L"g" + std::to_wstring(Ground));
        if (Bold) add(L"b");
        if (Dim) add(L"d");
        if (Italic) add(L"i");
        if (Under) add(L"u");
        return text;
    }

    Line Output::Parse(std::string_view bytes, Look& look)
    {
        auto text = Decode(bytes);
        Line line;
        std::wstring piece;
        auto flush = [&]
        {
            if (piece.empty()) return;
            auto now = look.Text();
            if (!line.Parts.empty() && line.Parts.back().Look == now) line.Parts.back().Text += piece;
            else line.Parts.push_back({ piece, now });
            piece.clear();
        };
        auto sgr = [&](std::vector<int> const& codes)
        {
            for (size_t i = 0; i < codes.size(); ++i)
            {
                int code = codes[i];
                if (code == 0) look = {};
                else if (code == 1) look.Bold = true;
                else if (code == 2) look.Dim = true;
                else if (code == 3) look.Italic = true;
                else if (code == 4) look.Under = true;
                else if (code == 22) look.Bold = look.Dim = false;
                else if (code == 23) look.Italic = false;
                else if (code == 24) look.Under = false;
                else if (code >= 30 && code <= 37) look.Colour = code - 30;
                else if (code >= 90 && code <= 97) look.Colour = code - 90 + 8;
                else if (code == 39) look.Colour = -1;
                else if (code >= 40 && code <= 47) look.Ground = code - 40;
                else if (code >= 100 && code <= 107) look.Ground = code - 100 + 8;
                else if (code == 49) look.Ground = -1;
                else if (code == 38 || code == 48)
                {
                    // 256 colours: the first 16 are the console's; the others and true colour are left out.
                    int* to = code == 38 ? &look.Colour : &look.Ground;
                    if (i + 2 < codes.size() && codes[i + 1] == 5)
                    {
                        *to = codes[i + 2] < 16 ? codes[i + 2] : -1;
                        i += 2;
                    }
                    else if (i + 4 < codes.size() && codes[i + 1] == 2)
                    {
                        *to = -1;
                        i += 4;
                    }
                }
            }
        };
        for (size_t i = 0; i < text.size(); ++i)
        {
            wchar_t c = text[i];
            if (c == 0x1B && i + 1 < text.size())
            {
                flush();
                wchar_t kind = text[i + 1];
                if (kind == L'[')
                {
                    size_t j = i + 2;
                    while (j < text.size() && (text[j] < 0x40 || text[j] > 0x7E)) ++j;
                    if (j < text.size() && text[j] == L'm')
                    {
                        std::vector<int> codes;
                        int number = 0;
                        bool any = false;
                        for (size_t k = i + 2; k < j; ++k)
                        {
                            if (iswdigit(text[k])) { number = number * 10 + (text[k] - L'0'); any = true; }
                            else if (text[k] == L';' || text[k] == L':') { codes.push_back(any ? number : 0); number = 0; any = false; }
                        }
                        codes.push_back(any ? number : 0);
                        sgr(codes);
                    }
                    i = j;
                }
                else if (kind == L']')
                {
                    // A title or a link: until BEL or ESC \.
                    size_t j = i + 2;
                    while (j < text.size() && text[j] != 0x07 && !(text[j] == 0x1B && j + 1 < text.size() && text[j + 1] == L'\\')) ++j;
                    i = j < text.size() && text[j] == 0x1B ? j + 1 : j;
                }
                else ++i;
                continue;
            }
            if (c == L'\r')
            {
                // Written over: only what comes after it is seen.
                flush();
                if (i + 1 < text.size())
                {
                    line.Parts.clear();
                }
                continue;
            }
            if (c == L'\t') piece += L"    ";
            else if (c >= 0x20 && c != 0x7F && c != 0x1B) piece.push_back(c);
        }
        flush();
        // No longer than one can read.
        size_t length = 0;
        for (size_t i = 0; i < line.Parts.size(); ++i)
        {
            auto& part = line.Parts[i];
            if (length + part.Text.size() > MostLine)
            {
                part.Text.resize(MostLine - length);
                part.Text += L"\x2026";
                line.Parts.resize(i + 1);
                break;
            }
            length += part.Text.size();
        }
        return line;
    }

    void Output::End(std::string_view bytes)
    {
        auto line = Parse(bytes, m_look);
        if (m_url.empty())
            if (auto plain = line.Plain(); plain.find(L"://") != std::wstring::npos) m_url = FindUrl(plain);
        m_lines.push_back(std::move(line));
        while (m_lines.size() > MostLines)
        {
            m_lines.pop_front();
            ++m_first;
        }
    }

    void Output::Feed(std::string_view bytes)
    {
        if (bytes.empty()) return;
        ++m_changes;
        size_t from = 0;
        for (size_t at; (at = bytes.find('\n', from)) != std::string_view::npos; from = at + 1)
        {
            m_pending.append(bytes.substr(from, at - from));
            End(m_pending);
            m_pending.clear();
        }
        m_pending.append(bytes.substr(from));
        // A line that never ends is broken, so that memory does not run out.
        if (m_pending.size() > MostLine * 4)
        {
            End(Whole(m_pending));
            m_pending.erase(0, Whole(m_pending).size());
        }
        auto look = m_look;
        m_open = m_pending.empty() ? Line{} : Parse(Whole(m_pending), look);
    }

    void Output::Typed(std::wstring const& text)
    {
        ++m_changes;
        // Its colours go on after the line, as they would have.
        auto line = m_pending.empty() ? Line{} : Parse(m_pending, m_look);
        if (!text.empty()) line.Parts.push_back({ text.substr(0, MostLine), L"in" });
        m_lines.push_back(std::move(line));
        while (m_lines.size() > MostLines)
        {
            m_lines.pop_front();
            ++m_first;
        }
        m_pending.clear();
        m_open = {};
    }

    void Output::Clear()
    {
        m_first += m_lines.size();
        m_lines.clear();
        m_open = {};
        m_pending.clear();
        m_look = {};
        m_url.clear();
        ++m_changes;
    }

    std::vector<Line> Output::From(size_t number) const
    {
        std::vector<Line> lines;
        for (size_t i = number > m_first ? number - m_first : 0; i < m_lines.size(); ++i) lines.push_back(m_lines[i]);
        if (!m_open.Parts.empty()) lines.push_back(m_open);
        return lines;
    }

    std::wstring Output::Text(size_t count) const
    {
        auto total = Count();
        auto lines = From(m_first + (total > count ? total - count : 0));
        std::wstring text;
        for (auto const& line : lines) text += line.Plain() + L"\n";
        return text;
    }
}
