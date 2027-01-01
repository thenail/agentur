#include "pch.h"
#include "Chat/Describe.h"
#include "Chat/Form.h"
#include "Render/Diff.h"
#include "Render/Markdown.h"
#include "Times.h"
#include <algorithm>
#include <cwctype>
#include <ctime>
#include <set>

namespace Agentur::Core::Chat
{
    namespace
    {
        using Json::TextOf;
        using Json::Value;
        using Render::DiffRow;

        Value Block(wchar_t const* type)
        {
            auto block = Value::MakeObject();
            block.Set(L"t", type);
            return block;
        }

        Value TextBlock(wchar_t const* type, std::wstring text)
        {
            auto block = Block(type);
            block.Set(L"text", std::move(text));
            return block;
        }

        Value Html(std::wstring_view markdown)
        {
            auto block = Block(L"html");
            block.Set(L"html", Render::MarkdownToHtml(markdown));
            return block;
        }

        Value Code(std::wstring text, std::wstring_view language, int firstLine = 0)
        {
            auto block = TextBlock(L"code", std::move(text));
            block.Set(L"lang", std::wstring(language));
            if (firstLine) block.Set(L"first", firstLine);
            return block;
        }

        void AppendAll(Value& to, Value const& from)
        {
            for (auto const& block : from.Items()) to.Append(block);
        }

        /// What a tool or sub-agent answered in words: Markdown, unless it
        /// is data after all.
        void AppendWords(Value& to, std::wstring const& text, Say const& say)
        {
            if (IsData(text)) AppendAll(to, WriteOut(Value(text), say));
            else to.Append(Html(text));
        }

        std::wstring FirstLine(std::wstring_view text)
        {
            auto start = text.find_first_not_of(L" \t\r\n");
            if (start == std::wstring_view::npos) return {};
            text.remove_prefix(start);
            return std::wstring(text.substr(0, text.find_first_of(L"\r\n")));
        }

        /// A line made of words the agent chose: notes and data left out.
        std::wstring AsLine(std::wstring const& text, Say const& say)
        {
            auto line = FirstLine(WithoutNotes(text));
            return line.empty() || IsData(text) || IsData(line) ? say(L"OtherActivity", {}) : line;
        }

        std::wstring Trimmed(std::wstring text)
        {
            auto last = text.find_last_not_of(L" \t\r\n");
            text.resize(last == std::wstring::npos ? 0 : last + 1);
            return text;
        }

        int NumberOf(Value const& object, std::wstring_view name)
        {
            auto value = object.Find(name);
            return value ? value->AsInt().value_or(0) : 0;
        }

        std::wstring Counted(Say const& say, wchar_t const* key, int count)
        {
            return say((std::wstring(key) + (count == 1 ? L"One" : L"Many")).c_str(), { std::to_wstring(count) });
        }

        // ------------------------------------------------------- changes

        std::wstring LanguageOf(std::wstring_view path)
        {
            auto dot = path.find_last_of(L'.');
            if (dot == std::wstring_view::npos || dot + 1 == path.size()) return {};
            std::wstring extension(path.substr(dot + 1));
            std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
            return extension;
        }
    }

    std::vector<DiffRow> ChangeOf(std::wstring_view tool, Value const& input, Value const& output)
    {
        auto patch = output.Find(L"structuredPatch");
        if (patch && !patch->Items().empty())
        {
            std::vector<DiffRow> rows;
            for (auto const& hunk : patch->Items())
            {
                int before = NumberOf(hunk, L"oldStart"), after = NumberOf(hunk, L"newStart");
                if (!rows.empty()) rows.push_back({ L'~' });
                auto lines = hunk.Find(L"lines");
                if (!lines) continue;
                for (auto const& entry : lines->Items())
                {
                    auto line = entry.AsString().value_or(L"");
                    wchar_t kind = line.empty() ? L' ' : line[0];
                    if (!line.empty()) line.erase(0, 1);
                    if (kind == L'-') rows.push_back({ L'-', before++, 0, line });
                    else if (kind == L'+') rows.push_back({ L'+', 0, after++, line });
                    else if (kind == L' ') rows.push_back({ L' ', before++, after++, line });
                }
            }
            return rows;
        }
        if (tool == L"Edit")
        {
            // Where in the file is not known yet, so no line numbers.
            auto rows = Render::Diff(TextOf(input, L"old_string"), TextOf(input, L"new_string"));
            for (auto& row : rows) row.Old = row.New = 0;
            return rows;
        }
        if (tool == L"MultiEdit")
        {
            // One of older conversations.
            std::vector<DiffRow> rows;
            if (auto edits = input.Find(L"edits"))
                for (auto const& edit : edits->Items())
                {
                    if (!rows.empty()) rows.push_back({ L'~' });
                    for (auto& row : ChangeOf(L"Edit", edit, {})) rows.push_back(std::move(row));
                }
            return rows;
        }
        return Render::Diff(L"", TextOf(input, tool == L"Write" ? L"content" : L"new_source"));
    }

    Value DiffBlock(std::vector<DiffRow> const& rows, std::wstring_view path)
    {
        auto list = Value::MakeArray();
        for (auto const& row : rows)
        {
            auto entry = Value::MakeArray();
            entry.Append(std::wstring(1, row.Kind));
            entry.Append(row.Old);
            entry.Append(row.New);
            entry.Append(Visible(row.Text));
            list.Append(entry);
        }
        auto block = Block(L"diff");
        block.Set(L"rows", list);
        block.Set(L"lang", LanguageOf(path));
        block.Set(L"file", std::wstring(path));
        return block;
    }

    namespace
    {
        std::wstring Size(std::vector<DiffRow> const& rows)
        {
            int added = Render::Added(rows), removed = Render::Removed(rows);
            std::wstring text;
            if (added) text = L"+" + std::to_wstring(added);
            if (removed) text += (text.empty() ? L"\x2212" : L" \x2212") + std::to_wstring(removed);
            return text;
        }

        bool IsChange(std::wstring_view tool) { return tool == L"Edit" || tool == L"MultiEdit" || tool == L"Write" || tool == L"NotebookEdit"; }

        std::wstring PathOf(Value const& input)
        {
            auto path = TextOf(input, L"file_path");
            return path.empty() ? TextOf(input, L"notebook_path") : path;
        }

        /// Claude Code keeps plans, and what background tasks print, in files
        /// of its own under names it makes up. Those say nothing to anyone.
        std::wstring NameOf(std::wstring const& path, Say const& say)
        {
            auto holds = [&](std::wstring_view part) { return path.find(part) != std::wstring::npos; };
            if (holds(L"\\.claude\\plans\\")) return say(L"PlanFile", {});
            if (holds(L"\\claude\\") && holds(L"\\tasks\\") && path.ends_with(L".output")) return say(L"TaskOutputFile", {});
            return FileName(path);
        }

        // ---------------------------------------------------- activities

        /// Tools whose line is one sentence with one thing from their input
        /// in it. What they were given and answered is written out below it.
        struct Wording
        {
            wchar_t const* Tool;
            wchar_t const* Key;
            wchar_t const* Field;
            wchar_t const* Icon;
        };
        constexpr Wording Wordings[]{
            { L"Skill", L"ToolSkill", L"skill", L"skill" },
            { L"Workflow", L"ToolWorkflow", L"description", L"agent" },
            { L"SendMessage", L"ToolSendMessage", L"to", L"agent" },
            { L"ListAgents", L"ToolListAgents", nullptr, L"agent" },
            { L"TaskStop", L"ToolTaskStop", nullptr, L"background" },
            { L"TaskOutput", L"ToolTaskOutput", nullptr, L"background" },
            { L"BashOutput", L"ToolTaskOutput", nullptr, L"background" },
            { L"KillShell", L"ToolTaskStop", nullptr, L"background" },
            { L"Monitor", L"ToolMonitor", L"description", L"background" },
            { L"CronCreate", L"ToolCronCreate", L"prompt", L"schedule" },
            { L"CronDelete", L"ToolCronDelete", nullptr, L"schedule" },
            { L"CronList", L"ToolCronList", nullptr, L"schedule" },
            { L"ScheduleWakeup", L"ToolWakeup", L"reason", L"schedule" },
            { L"RemoteTrigger", L"ToolRemoteTrigger", nullptr, L"schedule" },
            { L"Artifact", L"ToolArtifact", L"title", L"publish" },
            { L"SendUserFile", L"ToolSendFile", nullptr, L"publish" },
            { L"PushNotification", L"ToolNotification", L"message", L"publish" },
            { L"EnterPlanMode", L"ToolPlanMode", nullptr, L"mode" },
            { L"EnterWorktree", L"ToolEnterWorktree", L"name", L"mode" },
            { L"ExitWorktree", L"ToolExitWorktree", nullptr, L"mode" },
            { L"ListMcpResources", L"ToolListResources", nullptr, L"tool" },
            { L"ListMcpResourcesTool", L"ToolListResources", nullptr, L"tool" },
            { L"ReadMcpResource", L"ToolReadResource", L"uri", L"tool" },
            { L"ReadMcpResourceTool", L"ToolReadResource", L"uri", L"tool" },
            { L"ReportFindings", L"ToolFindings", nullptr, L"tool" },
        };

        struct Told
        {
            std::wstring Icon, Line, Right;
            Value Body{ Value::MakeArray() };
        };

        /// "Exit code 3" and what stands under it, taken apart.
        void TellFailure(Told& told, Item const& item, Say const& say, bool command)
        {
            auto text = WithoutNotes(item.Text);
            if (command && text.starts_with(L"Exit code "))
            {
                auto line = FirstLine(text);
                told.Right = say(L"EndedWith", { line.substr(10) });
                text.erase(0, line.size());
            }
            auto start = text.find_first_not_of(L" \t\r\n");
            text = start == std::wstring::npos ? L"" : Trimmed(text.substr(start));
            if (text.empty() || text.ends_with(L"returned no output)")) told.Body.Append(TextBlock(L"label", say(L"NoOutput", {})));
            else if (command) told.Body.Append(TextBlock(L"output", text));
            else AppendAll(told.Body, WriteOut(Value(text), say));
        }

        Value Links(Value rows)
        {
            auto block = Block(L"links");
            block.Set(L"items", std::move(rows));
            return block;
        }

        void TellSearch(Told& told, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            auto pattern = TextOf(item.Input, L"pattern");
            told.Icon = L"search";
            told.Line = pattern.empty() ? say(L"ToolSearching", {}) : say(L"ToolSearched", { pattern });
            if (item.State != State::Done) return;

            auto rows = Value::MakeArray();
            auto base = TextOf(item.Input, L"path");
            if (base.empty()) base = setting.Folder;
            auto full = [&](std::wstring const& path)
            {
                bool absolute = path.size() > 1 && (path[1] == L':' || path[0] == L'\\' || path[0] == L'/');
                return absolute || base.empty() ? path : base + L"\\" + path;
            };

            auto content = TextOf(item.Output, L"content");
            // A sub-agent's has only the text that the model read.
            auto files = item.Output.Find(L"filenames");
            bool onlyText = content.empty() && !files && !item.Text.empty();
            if (onlyText && TextOf(item.Input, L"output_mode") == L"content" && !item.Text.starts_with(L"No ")) content = item.Text;
            if (!content.empty())
            {
                // file:line:text, or file:line-text around a match.
                for (auto const& line : Render::SplitLines(content))
                {
                    auto row = Value::MakeObject();
                    size_t from = line.size() > 2 && line[1] == L':' ? 2 : 0;
                    auto one = line.find(L':', from);
                    auto two = one == std::wstring::npos ? one : line.find_first_not_of(L"0123456789", one + 1);
                    if (two != std::wstring::npos && two > one + 1)
                    {
                        auto path = line.substr(0, one);
                        row.Set(L"text", ShortPath(path, setting.Folder) + L":" + line.substr(one + 1, two - one - 1));
                        row.Set(L"note", line.substr(two + 1));
                        row.Set(L"file", full(path));
                        row.Set(L"line", _wtoi(line.substr(one + 1).c_str()));
                    }
                    else row.Set(L"text", line);
                    rows.Append(row);
                }
                told.Right = Counted(say, L"Lines", static_cast<int>(rows.Items().size()));
            }
            else
            {
                auto add = [&](std::wstring const& path)
                {
                    auto row = Value::MakeObject();
                    row.Set(L"text", ShortPath(path, setting.Folder));
                    row.Set(L"file", full(path));
                    rows.Append(row);
                };
                if (files)
                    for (auto const& file : files->Items()) add(file.AsString().value_or(L""));
                else if (onlyText && TextOf(item.Input, L"output_mode") != L"count")
                    // A path on each line, under "Found 2 files"; "No files found", and what was left out in brackets.
                    for (auto const& line : Render::SplitLines(item.Text))
                        if (!line.empty() && !line.starts_with(L"Found ") && !line.starts_with(L"No ") && line.front() != L'(' && line.front() != L'[') add(line);
                if (!onlyText || TextOf(item.Input, L"output_mode") != L"count") told.Right = Counted(say, L"Files", static_cast<int>(rows.Items().size()));
            }
            if (!rows.Items().empty()) told.Body.Append(Links(rows));
            else if (!item.Text.empty()) AppendAll(told.Body, WriteOut(Value(item.Text), say));
        }

        void TellWeb(Told& told, Item const& item, Say const& say)
        {
            told.Icon = L"web";
            if (item.Name == L"WebFetch")
            {
                auto url = TextOf(item.Input, L"url");
                told.Line = say(L"ToolFetched", { url });
                auto link = Value::MakeObject();
                link.Set(L"text", url);
                link.Set(L"url", url);
                auto links = Value::MakeArray();
                links.Append(link);
                told.Body.Append(Links(links));
                auto answer = TextOf(item.Output, L"result");
                if (answer.empty()) answer = item.Text;
                if (item.State == State::Done && !answer.empty()) AppendWords(told.Body, WithoutNotes(answer), say);
                return;
            }
            told.Line = say(L"ToolSearchedWeb", { TextOf(item.Input, L"query") });
            auto links = Value::MakeArray();
            std::wstring words;
            if (auto results = item.Output.Find(L"results"))
                for (auto const& result : results->Items())
                {
                    if (auto text = result.AsString()) words += *text + L"\n\n";
                    if (auto content = result.Find(L"content"))
                        for (auto const& page : content->Items())
                        {
                            auto row = Value::MakeObject();
                            row.Set(L"text", TextOf(page, L"title"));
                            row.Set(L"note", TextOf(page, L"url"));
                            row.Set(L"url", TextOf(page, L"url"));
                            links.Append(row);
                        }
                }
            if (!links.Items().empty()) told.Body.Append(Links(links));
            if (!words.empty()) AppendWords(told.Body, WithoutNotes(words), say);
        }

        void TellRead(Told& told, Item const& item, Setting const& setting)
        {
            auto path = PathOf(item.Input);
            told.Icon = L"read";
            told.Line = path.empty() ? setting.Say(L"ToolReading", {}) : setting.Say(L"ToolRead", { NameOf(path, setting.Say) });
            auto file = item.Output.Find(L"file");
            auto content = file ? TextOf(*file, L"content") : L"";
            if (!content.empty())
            {
                int first = (std::max)(1, NumberOf(*file, L"startLine"));
                int lines = NumberOf(*file, L"numLines");
                if (lines && lines < NumberOf(*file, L"totalLines"))
                    told.Right = setting.Say(L"LineRange", { std::to_wstring(first), std::to_wstring(first + lines - 1) });
                told.Body.Append(Code(content, LanguageOf(path), first));
            }
            else if (item.State == State::Done && item.Images.empty() && !item.Text.empty())
                AppendAll(told.Body, WriteOut(Value(item.Text), setting.Say));
        }

        void TellChange(Told& told, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            auto path = PathOf(item.Input);
            auto name = NameOf(path, say);
            bool isNew = item.Name == L"Write" && TextOf(item.Output, L"type") != L"update";
            told.Icon = L"edit";
            if (path.empty()) told.Line = say(L"ToolChanging", {});
            else if (item.State == State::Done) told.Line = say(isNew ? L"ToolCreated" : L"ToolEdited", { name });
            else told.Line = say(L"ToolEditing", { name });
            if (path.empty()) return;
            auto rows = ChangeOf(item.Name, item.Input, item.Output);
            told.Right = Size(rows);
            told.Body.Append(DiffBlock(rows, path));
        }

        void TellCommand(Told& told, Item const& item, Say const& say)
        {
            auto command = TextOf(item.Input, L"command");
            auto description = TextOf(item.Input, L"description");
            told.Icon = L"command";
            told.Line = !description.empty() ? description : command.empty() ? say(L"ToolCommand", {}) : say(item.State == State::Running ? L"ToolRunsCommand" : L"ToolRanCommand", {});
            if (!command.empty()) told.Body.Append(Code(Visible(command), item.Name == L"Bash" ? L"bash" : L"powershell"));
            if (item.State == State::Running && Json::IsSet(item.Input, L"run_in_background")) told.Right = say(L"InBackground", {});
            if (item.State != State::Done) return;

            if (!TextOf(item.Output, L"backgroundTaskId").empty())
            {
                told.Right = say(L"InBackground", {});
                return;
            }
            auto output = TextOf(item.Output, L"stdout");
            auto errors = TextOf(item.Output, L"stderr");
            if (output.empty() && errors.empty() && item.Output.IsNull()) output = item.Text;
            output = Trimmed(WithoutNotes(output));
            errors = Trimmed(WithoutNotes(errors));
            // One after the other, as in a terminal. Claude Code's begin with an
            // empty line.
            errors.erase(0, errors.find_first_not_of(L"\r\n"));
            if (!output.empty() && !errors.empty()) output += L"\n";
            output += errors;
            if (!output.empty()) told.Body.Append(TextBlock(L"output", output));
            if (output.empty() && item.Images.empty()) told.Body.Append(TextBlock(L"label", say(L"NoOutput", {})));
        }

        /// A sub-agent's own answer, without the notes the main agent gets
        /// around it.
        std::wstring AnswerOf(Item const& item)
        {
            std::wstring answer;
            if (auto content = item.Output.Find(L"content"))
                for (auto const& part : content->Items()) answer += TextOf(part, L"text");
            return WithoutNotes(answer);
        }

        void TellAnything(Told& told, Item const& item, Say const& say)
        {
            for (auto const& wording : Wordings)
            {
                if (item.Name != wording.Tool) continue;
                told.Icon = wording.Icon;
                auto field = wording.Field ? FirstLine(TextOf(item.Input, wording.Field)) : L"";
                told.Line = wording.Field && field.empty() ? Humanize(item.Name) : say(wording.Key, { field });
                break;
            }
            // The agent's own sentence for a tool that is not known here.
            if (auto title = TextOf(item.Details, L"title"); told.Line.empty() && !title.empty())
            {
                told.Icon = L"tool";
                told.Line = title;
            }
            if (told.Line.empty())
            {
                told.Icon = item.Name.starts_with(L"mcp__") ? L"plug" : L"tool";
                told.Line = Humanize(item.Name);
                if (told.Line.empty()) told.Line = say(L"OtherActivity", {});
            }
            if (item.Input.GetKind() == Value::Kind::Object && !item.Input.Members().empty())
                AppendAll(told.Body, WriteOut(item.Input, say));
            if (item.State != State::Done) return;
            // The text first: it is what the agent read. An MCP tool's is
            // often JSON, which WriteOut takes apart.
            auto text = WithoutNotes(item.Text);
            if (!text.empty())
            {
                told.Body.Append(TextBlock(L"label", say(L"Answer", {})));
                AppendAll(told.Body, WriteOut(Value(text), say));
            }
            else if (!item.Output.IsNull() && !item.Output.AsString())
            {
                told.Body.Append(TextBlock(L"label", say(L"Answer", {})));
                AppendAll(told.Body, WriteOut(item.Output, say));
            }
        }

        /// Where Claude Code has put all of an output that was too long.
        std::wstring SavedOutput(Item const& item)
        {
            if (auto path = TextOf(item.Output, L"persistedOutputPath"); !path.empty()) return path;
            constexpr std::wstring_view before = L"Full output saved to: ";
            auto note = item.Text.find(L"<persisted-output>");
            auto at = note == std::wstring::npos ? note : item.Text.find(before, note);
            if (at == std::wstring::npos) return {};
            at += before.size();
            return Trimmed(item.Text.substr(at, item.Text.find(L'\n', at) - at));
        }

        void TellActivity(Value& view, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            Told told;
            if (IsCommand(item.Name)) TellCommand(told, item, say);
            else if (IsChange(item.Name)) TellChange(told, item, setting);
            else if (item.Name == L"Read") TellRead(told, item, setting);
            else if (item.Name == L"Grep" || item.Name == L"Glob") TellSearch(told, item, setting);
            else if (item.Name == L"WebSearch" || item.Name == L"WebFetch") TellWeb(told, item, say);
            else if (item.Name == L"Agent" || item.Name == L"Task")
            {
                told.Icon = L"agent";
                told.Line = TextOf(item.Input, L"description");
                if (told.Line.empty()) told.Line = say(L"ToolAgent", {});
                if (auto prompt = TextOf(item.Input, L"prompt"); !prompt.empty()) told.Body.Append(TextBlock(L"text", prompt));
                auto answer = AnswerOf(item);
                if (!answer.empty())
                {
                    told.Body.Append(TextBlock(L"label", say(L"Answer", {})));
                    AppendWords(told.Body, answer, say);
                }
                if (auto doing = TextOf(item.Details, L"progress"); item.State == State::Running && !doing.empty()) told.Right = doing;
                view.Set(L"children", true);
            }
            else TellAnything(told, item, say);

            for (auto const& picture : item.Images)
            {
                auto block = Block(L"image");
                block.Set(L"src", picture);
                told.Body.Append(block);
            }
            if (item.State == State::Failed)
            {
                told.Right = say(L"Failed", {});
                TellFailure(told, item, say, IsCommand(item.Name));
            }
            if (auto saved = SavedOutput(item); !saved.empty())
            {
                auto row = Value::MakeObject();
                row.Set(L"text", say(L"OutputWhole", {}));
                row.Set(L"file", saved);
                auto rows = Value::MakeArray();
                rows.Append(row);
                told.Body.Append(Links(std::move(rows)));
            }
            if (item.State == State::Denied) told.Right = say(L"Denied", {});
            if (item.State == State::Stopped) told.Right = say(L"Stopped", {});

            view.Set(L"icon", told.Icon);
            view.Set(L"line", AsLine(told.Line, say));
            if (!told.Right.empty()) view.Set(L"right", told.Right);
            view.Set(L"body", told.Body);
            if (IsCommand(item.Name)) view.Set(L"io", true);
            // Its beginning is seen without a click. For one that failed it is
            // the end, where the error is, whatever the user has chosen.
            bool failed = item.State == State::Failed && IsCommand(item.Name) && item.Parent.empty();
            if (!told.Body.Items().empty() && (failed || (setting.Details && (IsCommand(item.Name) || IsChange(item.Name))))) view.Set(L"peek", failed ? L"end" : L"start");
        }

        // ------------------------------------------------------ requests

        /// What "always" would mean, in words; empty when it cannot be said
        /// exactly, and then it is not offered.
        std::wstring AlwaysMeans(Item const& item, Say const& say)
        {
            if (auto always = item.Details.Find(L"always"))
            {
                auto place = say(L"InConversation", {});
                if (Json::IsSet(*always, L"edits")) return say(L"AlwaysEdits", { place });
                if (auto tool = TextOf(*always, L"tool"); !tool.empty()) return say(L"AlwaysWhat", { say(L"AllOf", { Humanize(tool) }), place });
                std::wstring names;
                if (auto commands = always->Find(L"commands"))
                    for (auto const& command : commands->Items()) names += (names.empty() ? L"" : L", ") + Visible(command.AsString().value_or(L""));
                return names.empty() ? L"" : say(L"AlwaysWhat", { say(L"AllCommands", { names }), place });
            }
            auto suggestions = item.Details.Find(L"permission_suggestions");
            if (!suggestions || suggestions->Items().size() != 1 || Json::IsSet(item.Details, L"suppress_always_allow_rule")) return {};
            auto const& one = suggestions->Items().front();
            auto type = TextOf(one, L"type"), where = TextOf(one, L"destination");
            wchar_t const* place = where == L"session"                                         ? L"InConversation"
                                   : where == L"localSettings" || where == L"projectSettings" ? L"InProject"
                                   : where == L"userSettings"                                  ? L"InAllProjects"
                                                                                               : nullptr;
            if (!place) return {};

            if (type == L"setMode" && TextOf(one, L"mode") == L"acceptEdits") return say(L"AlwaysEdits", { say(place, {}) });
            std::wstring what;
            if (type == L"addRules" && TextOf(one, L"behavior") == L"allow")
            {
                auto rules = one.Find(L"rules");
                if (!rules) return {};
                for (auto const& rule : rules->Items())
                {
                    if (!what.empty()) what += L", ";
                    auto content = TextOf(rule, L"ruleContent");
                    what += content.empty() ? say(L"AllOf", { Humanize(TextOf(rule, L"toolName")) }) : Visible(content);
                }
            }
            else if (type == L"addDirectories")
            {
                auto folders = one.Find(L"directories");
                if (!folders) return {};
                for (auto const& folder : folders->Items())
                {
                    if (!what.empty()) what += L", ";
                    what += Visible(folder.AsString().value_or(L""));
                }
            }
            return what.empty() ? L"" : say(L"AlwaysWhat", { what, say(place, {}) });
        }

        void TellPermission(Value& view, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            auto body = Value::MakeArray();
            std::set<std::wstring> shown;
            std::wstring title, what;

            if (IsCommand(item.Name) && !TextOf(item.Input, L"command").empty())
            {
                title = say(L"AllowCommand", {});
                what = Visible(TextOf(item.Input, L"command"));
                if (auto description = TextOf(item.Input, L"description"); !description.empty())
                    body.Append(TextBlock(L"text", Visible(description)));
                body.Append(Code(what, item.Name == L"Bash" ? L"bash" : L"powershell"));
                body.Append(TextBlock(L"label", say(L"InFolder", { setting.Folder })));
                shown = { L"command", L"description" };
            }
            else if (IsChange(item.Name) && !PathOf(item.Input).empty())
            {
                auto path = PathOf(item.Input);
                what = Visible(ShortPath(path, setting.Folder));
                title = say(L"AllowChange", { Visible(FileName(path)) });
                body.Append(TextBlock(L"label", Visible(path)));
                body.Append(DiffBlock(ChangeOf(item.Name, item.Input, item.Details), path));
                shown = { L"file_path", L"notebook_path", L"old_string", L"new_string", L"content", L"new_source" };
                if (item.Name == L"MultiEdit") shown.insert(L"edits");
                // Off is what anyone would take for granted.
                if (!Json::IsSet(item.Input, L"replace_all")) shown.insert(L"replace_all");
            }
            else if (auto url = TextOf(item.Input, L"url"); item.Name == L"WebFetch" && !url.empty())
            {
                title = say(L"AllowWeb", {});
                what = Visible(url);
                body.Append(Code(what, L""));
                shown = { L"url" };
            }
            else
            {
                what = Humanize(item.Name);
                title = say(L"AllowTool", { what });
            }

            // Everything else it was given, known here or not: the user is
            // answering for all of it.
            auto rest = Value::MakeObject();
            for (auto const& [name, value] : item.Input.Members())
                if (!shown.contains(name)) rest.Set(name, value);
            if (!rest.Members().empty()) AppendAll(body, WriteOut(rest, say, true));

            if (auto who = TextOf(item.Details, L"who"); !who.empty()) body.Append(TextBlock(L"label", say(L"AskedBy", { Visible(who) })));
            if (auto blocked = TextOf(item.Details, L"blocked_path"); !blocked.empty())
                body.Append(TextBlock(L"label", say(L"OutsideFolder", { Visible(blocked) })));
            if (auto reason = TextOf(item.Details, L"decision_reason"); !reason.empty())
                body.Append(TextBlock(L"label", WithoutNotes(reason)));

            view.Set(L"card", L"permission");
            view.Set(L"title", title);
            view.Set(L"what", FirstLine(what));
            view.Set(L"body", body);
            if (auto always = AlwaysMeans(item, say); !always.empty()) view.Set(L"always", always);

            auto choice = TextOf(item.Output, L"choice");
            if (item.State == State::Denied) view.Set(L"line", say(L"YouDenied", { FirstLine(what) }));
            else if (item.State == State::Done) view.Set(L"line", say(choice == L"always" ? L"YouAlwaysAllowed" : L"YouAllowed", { FirstLine(what) }));
        }

        void TellQuestion(Value& view, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            view.Set(L"card", L"question");
            view.Set(L"title", say(L"AgentAsks", { setting.Names.Agent }));
            auto questions = Value::MakeArray();
            auto answered = Value::MakeArray();
            auto answers = item.Output.Find(L"answers");
            if (auto list = item.Input.Find(L"questions"))
                for (auto const& question : list->Items())
                {
                    auto text = TextOf(question, L"question");
                    auto entry = Value::MakeObject();
                    entry.Set(L"question", text);
                    entry.Set(L"header", TextOf(question, L"header"));
                    entry.Set(L"multi", Json::IsSet(question, L"multiSelect"));
                    auto options = Value::MakeArray();
                    if (auto given = question.Find(L"options"))
                        for (auto const& option : given->Items())
                        {
                            auto choice = Value::MakeObject();
                            choice.Set(L"label", TextOf(option, L"label"));
                            choice.Set(L"description", TextOf(option, L"description"));
                            if (auto preview = TextOf(option, L"preview"); !preview.empty())
                                // Often a drawing in letters, where each line and space counts.
                                choice.Set(L"preview", Render::MarkdownToHtml(preview.find(L"```") == std::wstring::npos ? L"```\n" + preview + L"\n```" : preview));
                            options.Append(choice);
                        }
                    entry.Set(L"options", options);
                    questions.Append(entry);

                    auto row = Value::MakeObject();
                    row.Set(L"name", text);
                    row.Set(L"text", answers ? TextOf(*answers, text) : L"");
                    answered.Append(row);
                }
            view.Set(L"questions", questions);
            auto own = TextOf(item.Output, L"response");
            if (item.State == State::Done && !own.empty()) view.Set(L"line", say(L"YouAnswered", { FirstLine(own) }));
            else if (item.State == State::Done) view.Set(L"answered", answered);
        }

        void TellRequest(Value& view, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            if (item.Name == L"AskUserQuestion") TellQuestion(view, item, setting);
            else if (item.Name == L"ExitPlanMode")
            {
                view.Set(L"card", L"plan");
                view.Set(L"title", say(L"PlanTitle", { setting.Names.Agent }));
                auto body = Value::MakeArray();
                body.Append(Html(TextOf(item.Input, L"plan")));
                view.Set(L"body", body);
                auto choice = TextOf(item.Output, L"choice");
                if (item.State == State::Done) view.Set(L"line", say(choice == L"edits" ? L"PlanApprovedEdits" : L"PlanApproved", {}));
                if (item.State == State::Denied) view.Set(L"line", say(L"PlanKept", {}));
            }
            else if (item.Name == L"elicitation")
            {
                view.Set(L"card", L"form");
                auto server = Visible(Humanize(TextOf(item.Input, L"mcp_server_name")));
                view.Set(L"title", server.empty() ? say(L"AgentAsks", { setting.Names.Agent }) : say(L"FormTitle", { server }));
                auto form = Form::Read(item.Input);
                auto body = Value::MakeArray();
                body.Append(TextBlock(L"text", Visible(TextOf(item.Input, L"message"))));
                auto url = TextOf(item.Input, L"url");
                if (!url.empty())
                {
                    // The whole address, to be read before it is opened.
                    body.Append(Code(Visible(url), L""));
                    view.Set(L"url", url);
                }
                else if (form.Unknown)
                {
                    body.Append(TextBlock(L"label", say(L"FormNotYet", {})));
                    view.Set(L"unknown", true);
                }
                else
                {
                    view.Set(L"fields", form.ToView());
                    // The agent's own question is in its words above.
                    if (Json::IsSet(item.Input, L"own")) view.Set(L"own", true);
                }
                if (!form.Unknown) body.Append(TextBlock(L"label", say(url.empty() ? L"FormSecrets" : L"FormLink", {})));
                view.Set(L"body", body);
                if (item.State == State::Denied) view.Set(L"line", say(L"FormDeclined", {}));
                if (item.State == State::Done)
                {
                    auto content = item.Output.Find(L"content");
                    auto told = content ? form.Tell(*content, say) : Value::MakeArray();
                    if (told.Items().empty()) view.Set(L"line", say(L"FormSent", {}));
                    else if (told.Items().size() == 1 && Json::IsSet(item.Input, L"own"))
                    {
                        // Its question says more than the field's name.
                        auto row = told.Items()[0];
                        if (auto question = Visible(TextOf(item.Input, L"message")); !question.empty()) row.Set(L"name", question);
                        auto one = Value::MakeArray();
                        one.Append(row);
                        view.Set(L"answered", one);
                    }
                    else view.Set(L"answered", told);
                }
            }
            else TellPermission(view, item, setting);

            view.Set(L"open", item.State == State::Open);
            if (item.State == State::Running)
            {
                view.Set(L"asked", true);
                view.Set(L"line", say(L"AskedElsewhere", {}));
            }
            if (item.State == State::Withdrawn || item.State == State::Stopped) view.Set(L"line", say(TextOf(item.Output, L"choice") == L"elsewhere" ? L"AnsweredElsewhere" : L"Withdrawn", {}));
            if (auto words = TextOf(item.Output, L"text"); !words.empty()) view.Set(L"said", words);
        }

        // ------------------------------------------------------- notices

        void TellNotice(Value& view, Item const& item, Setting const& setting)
        {
            auto const& say = setting.Say;
            auto const& names = setting.Names;
            auto const& name = item.Name;
            auto text = Trimmed(WithoutNotes(item.Text));
            auto number = [&](wchar_t const* field) { return std::to_wstring(NumberOf(item.Input, field)); };
            std::wstring line;
            bool withText = true;

            if (name == L"stopped") line = say(L"NoticeStopped", {});
            else if (name == L"retry") line = say(L"NoticeRetry", { number(L"attempt"), number(L"max_retries") });
            else if (name == L"compacted") line = say(L"NoticeCompacted", {});
            else if (name == L"compacting") line = say(L"NoticeCompacting", {});
            else if (name == L"compactFailed") line = say(L"NoticeCompactFailed", {});
            else if (name == L"limit")
            {
                auto at = item.Input.Find(L"resetsAt");
                auto seconds = at ? at->AsNumber().value_or(0) : 0;
                line = seconds ? say(L"NoticeLimitUntil", { Time::Clock(seconds * 1000) }) : say(L"NoticeLimit", {});
            }
            else if (name == L"denied") line = say(L"NoticeDenied", { Humanize(TextOf(item.Input, L"tool_name")) });
            else if (name == L"model") line = say(L"NoticeModel", { TextOf(item.Input, L"fallback_model") });
            else if (name == L"refused") line = say(L"NoticeRefused", {});
            else if (name == L"hook") line = say(L"NoticeHook", {});
            else if (name == L"serverFailed" || name == L"serverSignIn")
            {
                // As the user named them, to be found by it.
                std::wstring servers;
                if (auto list = item.Input.Find(L"servers"))
                    for (auto const& server : list->Items())
                        servers += (servers.empty() ? L"" : L", ") + Visible(server.AsString().value_or(L""));
                line = say(name == L"serverFailed" ? L"NoticeServerFailed" : L"NoticeServerSignIn", { servers });
            }
            else if (name == L"signIn") line = say(L"NoticeSignIn", { names.Tool });
            else if (name == L"failed") line = say(L"NoticeFailed", {});
            else if (name == L"ended") line = say(L"NoticeEnded", { names.Tool });
            else if (name == L"continued")
            {
                auto task = AsLine(TextOf(item.Input, L"task"), say);
                line = !TextOf(item.Input, L"task").empty()        ? say(L"NoticeContinuedTask", { task })
                       : Json::IsSet(item.Input, L"scheduled") ? say(L"NoticeContinuedTime", {})
                                                               : say(L"NoticeContinued", {});
            }
            else if (name == L"lost")
            {
                std::wstring what;
                if (auto tasks = item.Input.Find(L"tasks"))
                    for (auto const& task : tasks->Items())
                        what += (what.empty() ? L"" : L", ") + AsLine(task.AsString().value_or(L""), say);
                if (Json::IsSet(item.Input, L"scheduled")) what += (what.empty() ? L"" : L", ") + say(L"NoticeLostTime", {});
                line = say(L"NoticeLost", { names.Tool, what });
            }
            else if (name == L"notStarted") line = say(L"NoticeNotStarted", { names.Tool });
            else if (name == L"remoteFailed") line = say(L"NoticeRemoteFailed", {});
            else if (name == L"remoteLost") line = say(L"NoticeRemoteLost", {});
            else if (name == L"remoteNotOffered") line = say(L"NoticeRemoteNotOffered", {});
            else if (name == L"commit")
            {
                auto files = NumberOf(item.Input, L"files");
                line = say(L"NoticeCommit", { Visible(TextOf(item.Input, L"title")) });
                if (files) line += L" \x00B7 " + Counted(say, L"Files", files);
            }
            else if (name == L"chosen")
            {
                line = Visible(TextOf(item.Input, L"model"));
                constexpr std::pair<wchar_t const*, wchar_t const*> efforts[]{ { L"low", L"EffortLow" }, { L"medium", L"EffortMedium" },
                    { L"high", L"EffortHigh" }, { L"xhigh", L"EffortXhigh" }, { L"max", L"EffortMax" } };
                if (auto effort = TextOf(item.Input, L"effort"); !effort.empty())
                {
                    auto known = std::find_if(std::begin(efforts), std::end(efforts), [&](auto const& each) { return effort == each.first; });
                    line += L" \x00B7 " + (known != std::end(efforts) ? say(known->second, {}) : Humanize(effort));
                }
            }
            else if (name == L"notSaved") line = say(L"NoticeNotSaved", {});
            else if (name == L"cleared") line = say(L"NoticeCleared", {});
            else if (name == L"says")
            {
                bool data = IsData(text);
                line = data || text.empty() ? say(L"OtherActivity", {}) : text;
                withText = data;
            }
            else
            {
                // An event of a kind not known here.
                line = say(L"OtherActivity", {});
                view.Set(L"body", WriteOut(item.Input, say));
                withText = false;
            }
            view.Set(L"line", line);
            if (withText && !text.empty())
            {
                auto body = Value::MakeArray();
                AppendAll(body, WriteOut(Value(text), say));
                view.Set(L"body", body);
            }
            if (item.State == State::Failed) view.Set(L"bad", true);
        }
    }

    std::wstring ChangedFile(Item const& item)
    {
        if (!IsChange(item.Name)) return {};
        auto path = PathOf(item.Input);
        // Claude Code's own plans are not the user's files.
        return path.find(L"\\.claude\\plans\\") == std::wstring::npos ? path : std::wstring();
    }

    std::wstring CanRetry(std::vector<Item const*> const& items)
    {
        for (auto at = items.rbegin(); at != items.rend(); ++at)
        {
            auto const& item = **at;
            if (item.Removed || !item.Parent.empty() || item.Kind == Kind::Task || item.Name.starts_with(L"server")) continue;
            bool may = item.Kind == Kind::Notice && item.State == State::Failed && (item.Name == L"failed" || item.Name == L"limit" || item.Name == L"ended");
            return may ? item.Id : std::wstring();
        }
        return {};
    }

    std::wstring FileCalled(std::vector<Item const*> const& items, std::wstring_view name)
    {
        // Its end from the line on: not the C: before.
        auto mark = name.find_first_of(L":#", 2);
        auto line = mark == std::wstring_view::npos ? std::wstring_view() : name.substr(mark);
        std::wstring wanted(name.substr(0, mark));
        std::replace(wanted.begin(), wanted.end(), L'/', L'\\');
        if (wanted.starts_with(L".\\")) wanted.erase(0, 2);
        if (wanted.empty()) return {};
        std::wstring found;
        for (auto item : items)
        {
            if (item->Kind != Kind::Activity) continue;
            auto path = PathOf(item->Input);
            std::replace(path.begin(), path.end(), L'/', L'\\');
            if (path.size() <= wanted.size() || path[path.size() - wanted.size() - 1] != L'\\' ||
                _wcsicmp(path.c_str() + path.size() - wanted.size(), wanted.c_str()) != 0) continue;
            if (!found.empty() && _wcsicmp(found.c_str(), path.c_str()) != 0) return {};
            found = path;
        }
        return found.empty() ? found : found + std::wstring(line);
    }

    bool IsAnswerOf(Item const& call, Item const& words)
    {
        auto said = Trimmed(WithoutNotes(words.Text));
        return words.Kind == Kind::Answer && !said.empty() && AnswerOf(call).find(said) != std::wstring::npos;
    }

    bool IsCommand(std::wstring_view tool) { return tool == L"Bash" || tool == L"PowerShell"; }

    bool IsOpenPermission(Item const& item)
    {
        return item.Kind == Kind::Request && item.State == State::Open
            && item.Name != L"AskUserQuestion" && item.Name != L"ExitPlanMode" && item.Name != L"elicitation";
    }

    bool IsHidden(std::wstring_view tool)
    {
        constexpr std::wstring_view hidden[]{ L"ToolSearch", L"TaskGet", L"TaskList", L"TaskCreate", L"TaskUpdate",
                                              L"TodoWrite", L"AskUserQuestion", L"ExitPlanMode" };
        return std::find(std::begin(hidden), std::end(hidden), tool) != std::end(hidden);
    }

    Value Describe(Item const& item, Setting const& setting)
    {
        auto const& say = setting.Say;
        auto view = Value::MakeObject();
        view.Set(L"id", item.Id);
        if (item.Removed)
        {
            view.Set(L"removed", true);
            return view;
        }
        if (!item.Parent.empty()) view.Set(L"parent", item.Parent);
        constexpr wchar_t const* states[]{ L"running", L"open", L"done", L"failed", L"denied", L"stopped", L"withdrawn" };
        view.Set(L"state", states[static_cast<int>(item.State)]);

        switch (item.Kind)
        {
        case Kind::User:
            view.Set(L"kind", L"user");
            view.Set(L"text", item.Text);
            if (setting.Details && item.Started > 1e12) view.Set(L"time", Time::Clock(item.Started));
            if (!item.Images.empty())
            {
                auto pictures = Value::MakeArray();
                for (auto const& picture : item.Images) pictures.Append(picture);
                view.Set(L"images", pictures);
            }
            if (auto files = item.Details.Find(L"files"))
            {
                auto list = Value::MakeArray();
                for (auto const& each : files->Items())
                {
                    auto file = Value::MakeObject();
                    file.Set(L"name", TextOf(each, L"name"));
                    file.Set(L"path", TextOf(each, L"path"));
                    list.Append(file);
                }
                view.Set(L"files", list);
            }
            break;
        case Kind::Answer:
            view.Set(L"kind", L"answer");
        {
            // Nothing but data is what was asked for, and shown as the code it is.
            auto text = WithoutNotes(item.Text);
            view.Set(L"html", Render::MarkdownToHtml(IsData(text) ? L"````json\n" + text + L"\n````" : item.State == State::Running ? Render::SoFar(text) : text));
            break;
        }
        case Kind::Thinking:
        {
            // Claude Code often keeps the words of a thought to itself. Then
            // there is nothing to open, and once it is over only how long it took.
            auto thought = Trimmed(WithoutNotes(item.Text));
            int seconds = item.Ended && item.Started ? static_cast<int>((item.Ended - item.Started) / 1000 + 0.5) : 0;
            if (item.State != State::Running && thought.empty() && !(setting.Details && seconds > 0))
            {
                view.Set(L"removed", true);
                return view;
            }
            view.Set(L"kind", L"activity");
            view.Set(L"icon", L"thinking");
            if (item.State == State::Running) view.Set(L"line", say(L"Thinking", {}));
            else view.Set(L"line", seconds > 0 ? say(L"ThoughtFor", { std::to_wstring(seconds) }) : say(L"Thought", {}));
            auto body = Value::MakeArray();
            if (!thought.empty()) body.Append(Html(thought));
            // What it is about, as far as there is room beside it.
            if (auto about = Render::FirstWords(thought); !about.empty()) view.Set(L"about", about);
            view.Set(L"body", body);
            break;
        }
        case Kind::Activity:
            view.Set(L"kind", L"activity");
            TellActivity(view, item, setting);
            break;
        case Kind::Request:
            view.Set(L"kind", L"card");
            TellRequest(view, item, setting);
            break;
        case Kind::Task:
        {
            view.Set(L"kind", L"card");
            view.Set(L"card", L"task");
            view.Set(L"open", item.State == State::Running);
            auto name = AsLine(item.Name, say);
            view.Set(L"title", name);
            wchar_t const* key = item.State == State::Running  ? L"TaskRunning"
                                 : item.State == State::Failed ? L"TaskFailed"
                                 : item.State == State::Stopped ? L"TaskStopped"
                                                               : L"TaskDone";
            view.Set(L"status", say(key, {}));
            view.Set(L"line", say(key, {}) + L": " + name);
            if (auto output = Trimmed(WithoutNotes(item.Text)); !output.empty())
            {
                auto body = Value::MakeArray();
                body.Append(TextBlock(L"output", output));
                view.Set(L"body", body);
            }
            break;
        }
        case Kind::Todo:
        {
            view.Set(L"kind", L"todo");
            int done = 0, all = 0;
            std::wstring doing;
            auto rows = Value::MakeArray();
            for (auto const& task : item.Input.Items())
            {
                ++all;
                auto state = TextOf(task, L"status");
                auto title = TextOf(task, L"content");
                if (state == L"completed") ++done;
                if (state == L"in_progress" && doing.empty())
                    doing = TextOf(task, L"activeForm").empty() ? title : TextOf(task, L"activeForm");
                auto row = Value::MakeObject();
                row.Set(L"text", title);
                row.Set(L"state", state == L"completed" ? L"done" : state == L"in_progress" ? L"running" : L"waiting");
                rows.Append(row);
            }
            view.Set(L"line", say(L"TodoCount", { std::to_wstring(done), std::to_wstring(all) }));
            if (!doing.empty()) view.Set(L"about", doing);
            view.Set(L"state", all && done == all ? L"done" : L"");
            view.Set(L"tasks", rows);
            break;
        }
        case Kind::Notice:
            view.Set(L"kind", L"notice");
            TellNotice(view, item, setting);
            break;
        }
        // Only its beginning was kept (Chat/Shorten.h).
        if (auto cut = item.Details.Find(L"cut"); cut && (item.Kind == Kind::Activity || item.Kind == Kind::Task))
        {
            auto there = view.Find(L"body");
            auto body = there ? *there : Value::MakeArray();
            body.Append(TextBlock(L"label", say(L"OutputCut", { Bytes(static_cast<long long>(cut->AsNumber().value_or(0))) })));
            view.Set(L"body", body);
        }
        return view;
    }
}
