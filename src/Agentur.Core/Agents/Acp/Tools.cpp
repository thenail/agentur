#include "pch.h"
#include "Agents/Acp/Tools.h"
#include "Render/Diff.h"
#include <algorithm>
#include <cwctype>

namespace Agentur::Core::Agents::Acp::Tools
{
    using Chat::Item;
    using Chat::State;
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        /// A member under another name; nothing when it is not there.
        void Move(Value& to, wchar_t const* name, Value const& from, wchar_t const* old)
        {
            if (auto value = from.Find(old)) to.Set(name, *value);
        }

        std::wstring Lower(std::wstring text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
            return text;
        }

        std::wstring WithoutReturns(std::wstring text)
        {
            std::erase(text, L'\r');
            return text;
        }

        /// "rooms-list_rooms": a server's name and a tool's.
        std::wstring McpName(std::wstring const& title)
        {
            auto dash = title.find(L'-');
            if (dash == std::wstring::npos || dash == 0 || dash + 1 == title.size() || title.find_first_of(L" \t/\\:.") != std::wstring::npos) return {};
            return L"mcp__" + title.substr(0, dash) + L"__" + title.substr(dash + 1);
        }

        /// Reads the notes that Copilot puts under what a command wrote, for
        /// its model: "<shellId: 0 completed with exit code 3>".
        struct Ran
        {
            std::wstring Text;
            int Code{ 0 };
            /// It goes on by itself.
            std::wstring Background;
        };
        Ran WithoutShell(std::wstring const& text)
        {
            Ran ran{ text };
            for (;;)
            {
                auto last = ran.Text.find_last_not_of(L" \t\r\n");
                if (last == std::wstring::npos || ran.Text[last] != L'>') break;
                auto start = ran.Text.rfind(L'\n', last);
                start = start == std::wstring::npos ? 0 : start + 1;
                auto note = ran.Text.substr(start, last - start + 1);
                auto shell = note.find(L"shellId: ");
                if (note[0] != L'<' || (shell == std::wstring::npos && !note.starts_with(L"<command with id"))) break;
                if (auto code = note.find(L"exit code "); code != std::wstring::npos) ran.Code = _wtoi(note.c_str() + code + 10);
                else if (shell != std::wstring::npos && (note.find(L"in background") != std::wstring::npos || note.find(L"still running") != std::wstring::npos))
                    ran.Background = note.substr(shell + 9, note.find_first_of(L" >", shell + 9) - shell - 9);
                ran.Text.resize(start);
            }
            auto last = ran.Text.find_last_not_of(L" \t\r\n");
            ran.Text.resize(last == std::wstring::npos ? 0 : last + 1);
            return ran;
        }

        /// The files a call changes, when it says so itself.
        std::vector<Value const*> Changes(Value const& call)
        {
            std::vector<Value const*> changes;
            if (auto content = call.Find(L"content"))
                for (auto const& each : content->Items())
                    if (TextOf(each, L"type") == L"diff") changes.push_back(&each);
            return changes;
        }

        Value Text(std::wstring const& text)
        {
            auto part = Value::MakeObject();
            part.Set(L"type", L"text");
            part.Set(L"text", text);
            auto list = Value::MakeArray();
            list.Append(part);
            return list;
        }
    }

    void Take(Item& item, Value const& call)
    {
        auto title = TextOf(call, L"title"), kind = TextOf(call, L"kind");
        auto raw = call.Find(L"rawInput");
        Value const given = raw && raw->GetKind() == Value::Kind::Object ? *raw : Value::MakeObject();
        auto has = [&](wchar_t const* name) { return given.Find(name) != nullptr; };
        auto input = Value::MakeObject();
        auto as = [&](wchar_t const* name) { item.Name = name; item.Input = std::move(input); };

        // First: what is in a server's tool may look like any of the others.
        if (auto name = McpName(title); !name.empty() && title != TextOf(given, L"command"))
        {
            input = given;
            return as(name.c_str());
        }
        if (kind == L"execute" && has(L"command"))
        {
            Move(input, L"command", given, L"command");
            Move(input, L"description", given, L"description");
            return as(L"PowerShell");
        }
        // Where it is in full, when the path is from the folder.
        auto path = [&]
        {
            auto locations = call.Find(L"locations");
            if (locations && locations->Items().size() == 1)
                if (auto full = TextOf(locations->Items()[0], L"path"); !full.empty()) return input.Set(L"file_path", full);
            Move(input, L"file_path", given, L"path");
        };
        if (has(L"old_str") && has(L"path"))
        {
            Move(input, L"file_path", given, L"path");
            Move(input, L"old_string", given, L"old_str");
            Move(input, L"new_string", given, L"new_str");
            return as(L"Edit");
        }
        // OpenCode's.
        if (has(L"oldString") && has(L"path"))
        {
            path();
            Move(input, L"old_string", given, L"oldString");
            Move(input, L"new_string", given, L"newString");
            return as(L"Edit");
        }
        if (has(L"file_text") && has(L"path"))
        {
            Move(input, L"file_path", given, L"path");
            Move(input, L"content", given, L"file_text");
            return as(L"Write");
        }
        if (kind == L"edit" && has(L"content") && has(L"path"))
        {
            path();
            Move(input, L"content", given, L"content");
            return as(L"Write");
        }
        if (auto changes = Changes(call); !changes.empty())
        {
            Move(input, L"file_path", *changes[0], L"path");
            Move(input, L"old_string", *changes[0], L"oldText");
            Move(input, L"new_string", *changes[0], L"newText");
            // Several files in one go: all of them, each under its name.
            if (changes.size() > 1)
            {
                auto files = Value::MakeArray();
                for (auto change : changes) files.Append(TextOf(*change, L"path"));
                input.Set(L"files", files);
            }
            return as(L"Edit");
        }
        if (has(L"pattern"))
        {
            Move(input, L"pattern", given, L"pattern");
            if (auto paths = given.Find(L"paths"))
                if (auto one = paths->AsString()) input.Set(L"path", *one);
            return as(title.starts_with(L"Finding") || title == L"glob" ? L"Glob" : L"Grep");
        }
        if (has(L"url"))
        {
            Move(input, L"url", given, L"url");
            return as(L"WebFetch");
        }
        if (has(L"query") && has(L"description"))
        {
            // Its own small database. The task list is in it, and comes as
            // one by itself.
            auto query = Lower(TextOf(given, L"query"));
            if (query.find(L"todo") != std::wstring::npos) return as(L"TodoWrite");
        }
        else if (has(L"query") && given.Members().size() == 1)
        {
            Move(input, L"query", given, L"query");
            return as(L"WebSearch");
        }
        if ((has(L"agent_type") || has(L"subagent_type")) && has(L"prompt"))
        {
            Move(input, L"description", given, L"description");
            Move(input, L"prompt", given, L"prompt");
            return as(L"Agent");
        }
        if (has(L"skill"))
        {
            Move(input, L"skill", given, L"skill");
            return as(L"Skill");
        }
        if (title == L"ask_user" || (has(L"requestedSchema") && has(L"message")))
        {
            input = given;
            return as(L"AskUserQuestion");
        }
        if (title == L"report_intent" || title == L"todowrite" || (has(L"intent") && given.Members().size() == 1)) return as(L"TodoWrite");
        if (title == L"Stopping shell session") return as(L"KillShell");
        if (title == L"Reading shell output" || title == L"Listing shell sessions") return as(L"BashOutput");
        if (has(L"path") && kind == L"read")
        {
            path();
            if (auto range = given.Find(L"view_range"); range && range->Items().size() == 2)
            {
                input.Set(L"offset", range->Items()[0]);
                input.Set(L"to", range->Items()[1]);
            }
            return as(L"Read");
        }
        input = given;
        // Titles are sentences, unless they are a tool's name after all.
        item.Details = Value::MakeObject();
        if (title.find(L' ') != std::wstring::npos) item.Details.Set(L"title", title);
        as(title.empty() ? L"tool" : title.c_str());
    }

    void Finish(Item& item, Value const& update)
    {
        auto raw = update.Find(L"rawOutput");
        std::wstring text;
        if (raw) text = raw->AsString().value_or(TextOf(*raw, L"content"));
        if (text.empty())
            if (auto content = update.Find(L"content"))
                for (auto const& part : content->Items())
                    if (auto inner = part.Find(L"content"); inner && !TextOf(*inner, L"text").empty()) text += (text.empty() ? L"" : L"\n") + TextOf(*inner, L"text");
        text = WithoutReturns(text);

        item.Images.clear();
        auto picture = [&](Value const& part)
        {
            if (auto media = TextOf(part, L"mimeType"); TextOf(part, L"type") == L"image" && media.starts_with(L"image/"))
                item.Images.push_back(L"data:" + media + L";base64," + TextOf(part, L"data"));
        };
        if (auto parts = raw ? raw->Find(L"contents") : nullptr)
            for (auto const& part : parts->Items()) picture(part);
        if (auto content = update.Find(L"content"); content && item.Images.empty())
            for (auto const& part : content->Items())
                if (auto inner = part.Find(L"content")) picture(*inner);

        item.Output = {};
        item.State = State::Done;
        // OpenCode's: what it found out about the call.
        Value const none;
        auto meta = raw ? raw->Find(L"metadata") : nullptr;
        auto const& about = meta ? *meta : none;
        if (TextOf(update, L"status") == L"failed")
        {
            auto error = raw ? TextOf(*raw, L"error") : L"";
            bool rejected = raw && (TextOf(*raw, L"code") == L"rejected" || error == L"The user declined this tool call");
            item.State = rejected ? State::Denied : State::Failed;
            item.Text = rejected ? L"" : raw && !TextOf(*raw, L"message").empty() ? TextOf(*raw, L"message") : !error.empty() ? error : text;
            return;
        }
        auto detailed = raw ? TextOf(*raw, L"detailedContent") : L"";
        if (auto files = about.Find(L"files"); files && detailed.empty())
            for (auto const& each : files->Items()) detailed += TextOf(each, L"patch");
        auto output = Value::MakeObject();
        auto const& name = item.Name;

        if (name == L"PowerShell")
        {
            auto ran = WithoutShell(text);
            if (auto code = about.Find(L"exit"); code && !ran.Code) ran.Code = code->AsInt().value_or(0);
            if (ran.Code)
            {
                item.State = State::Failed;
                item.Text = L"Exit code " + std::to_wstring(ran.Code) + L"\n" + ran.Text;
                return;
            }
            output.Set(L"stdout", ran.Text);
            if (!ran.Background.empty()) output.Set(L"backgroundTaskId", ran.Background);
            text.clear();
        }
        else if (name == L"BashOutput" || name == L"KillShell")
        {
            text = WithoutShell(text).Text;
            // A list for its model, with numbers of its own in it.
            if (text.find(L"shellId:") != std::wstring::npos) text.clear();
            output = {};
        }
        else if (name == L"Edit" || name == L"Write")
        {
            output.Set(L"structuredPatch", HunksIn(detailed));
            if (name == L"Write") output.Set(L"type", L"create");
        }
        else if (name == L"Read" && detailed.find(L"diff --git") != std::wstring::npos)
        {
            // Not so for a folder, which is only listed.
            auto lines = static_cast<int>(Render::SplitLines(text).size());
            auto from = item.Input.Find(L"offset");
            auto file = Value::MakeObject();
            file.Set(L"content", text);
            file.Set(L"startLine", from ? from->AsInt().value_or(1) : 1);
            file.Set(L"numLines", lines);
            // How long it is in all is not said, only that this is a part.
            file.Set(L"totalLines", from ? lines + 1 : lines);
            output.Set(L"file", file);
            text.clear();
        }
        else if (name == L"Read" && text.starts_with(L"Read file "))
        {
            // OpenCode's: "Read file a.cpp, lines 3-9", then "3: " before each.
            auto lines = Render::SplitLines(text);
            auto header = lines.front();
            lines.erase(lines.begin());
            int first = 0;
            std::wstring content;
            for (auto const& line : lines)
            {
                auto colon = line.find(L": ");
                bool numbered = colon != std::wstring::npos && colon > 0 && std::all_of(line.begin(), line.begin() + colon, [](wchar_t c) { return iswdigit(c) != 0; });
                if (line.empty()) continue;
                if (!numbered)
                {
                    // Not as was thought: as it came.
                    first = -1;
                    break;
                }
                if (!first) first = _wtoi(line.c_str());
                if (!content.empty()) content += L'\n';
                content += line.substr(colon + 2);
            }
            if (first > 0)
            {
                auto count = static_cast<int>(Render::SplitLines(content).size());
                auto file = Value::MakeObject();
                file.Set(L"content", content);
                file.Set(L"startLine", first);
                file.Set(L"numLines", count);
                // Whole, unless a part was asked for or it says there is more.
                bool part = item.Input.Find(L"offset") || header.find(L"lines 1-") == std::wstring::npos || Json::IsSet(about, L"truncated");
                file.Set(L"totalLines", part ? first + count : count);
                output.Set(L"file", file);
                text.clear();
            }
        }
        else if (name == L"Grep" || name == L"Glob")
        {
            auto lines = text.starts_with(L"No matches") || text.starts_with(L"No files") ? std::vector<std::wstring>{} : Render::SplitLines(text);
            // "file:12:the line", or only files.
            bool places = !lines.empty() && std::all_of(lines.begin(), lines.end(), [](std::wstring const& line)
            {
                auto one = line.find(L':', line.size() > 2 && line[1] == L':' ? 2 : 0);
                return line == L"--" || (one != std::wstring::npos && one + 1 < line.size() && iswdigit(line[one + 1]));
            });
            if (places) output.Set(L"content", text);
            else
            {
                auto files = Value::MakeArray();
                for (auto const& line : lines)
                    if (!line.empty()) files.Append(line);
                output.Set(L"filenames", files);
            }
        }
        else if (name == L"Agent") output.Set(L"content", Text(text));
        else if (name == L"WebSearch")
        {
            auto results = Value::MakeArray();
            results.Append(text);
            output.Set(L"results", results);
        }
        else output = {};
        item.Output = std::move(output);
        item.Text = std::move(text);
    }

    Value HunksIn(std::wstring_view diff)
    {
        auto hunks = Value::MakeArray();
        Value hunk, lines;
        bool inside = false;
        auto end = [&]
        {
            if (!inside) return;
            // Copilot counts what comes after the file's last line end as a line.
            auto last = lines.Items().size();
            if (last && lines.Items().back().AsString() == L" ")
            {
                auto fewer = Value::MakeArray();
                for (size_t i = 0; i + 1 < last; ++i) fewer.Append(lines.Items()[i]);
                lines = std::move(fewer);
            }
            hunk.Set(L"lines", lines);
            hunks.Append(hunk);
            inside = false;
        };
        for (auto const& line : Render::SplitLines(WithoutReturns(std::wstring(diff))))
        {
            if (line.starts_with(L"@@ -"))
            {
                end();
                auto plus = line.find(L" +");
                if (plus == std::wstring::npos) continue;
                hunk = Value::MakeObject();
                hunk.Set(L"oldStart", _wtoi(line.c_str() + 4));
                hunk.Set(L"newStart", _wtoi(line.c_str() + plus + 2));
                lines = Value::MakeArray();
                inside = true;
            }
            else if (line.starts_with(L"diff --git")) end();
            else if (inside && !line.empty() && (line[0] == L' ' || line[0] == L'+' || line[0] == L'-')) lines.Append(line);
        }
        end();
        return hunks;
    }
}
