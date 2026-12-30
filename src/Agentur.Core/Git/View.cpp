#include "pch.h"
#include "Git/View.h"
#include "Chat/Describe.h"
#include "Render/Diff.h"
#include "Times.h"
#include <algorithm>
#include <cwctype>

namespace Agentur::Core::Git
{
    namespace
    {
        using Chat::Say;
        using Json::Value;

        /// A file with more changed lines than this is opened in the editor.
        constexpr size_t MostRows = 4000;

        std::wstring Counted(Say const& say, wchar_t const* key, int count)
        {
            return say((std::wstring(key) + (count == 1 ? L"One" : L"Many")).c_str(), { std::to_wstring(count) });
        }

        std::wstring Lines(int added, int removed)
        {
            std::wstring text;
            if (added) text = L"+" + std::to_wstring(added);
            if (removed) text += (text.empty() ? L"\x2212" : L" \x2212") + std::to_wstring(removed);
            return text;
        }

        struct Look
        {
            wchar_t const* Class;
            wchar_t const* Key;
        };
        Look LookOf(Change change)
        {
            switch (change)
            {
            case Change::New: return { L"new", L"GitNew" };
            case Change::Deleted: return { L"deleted", L"GitDeleted" };
            case Change::Renamed: return { L"renamed", L"GitRenamed" };
            case Change::Conflict: return { L"conflict", L"GitConflict" };
            default: return { L"modified", L"GitModified" };
            }
        }

        Value Row(std::wstring const& key, std::wstring shown, Change change, Say const& say)
        {
            auto row = Value::MakeObject();
            auto look = LookOf(change);
            auto state = say(look.Key, {});
            auto slash = shown.find_last_of(L"/\\");
            row.Set(L"key", key);
            row.Set(L"name", Chat::Visible(slash == std::wstring::npos ? shown : shown.substr(slash + 1)));
            row.Set(L"folder", slash == std::wstring::npos ? L"" : Chat::Visible(shown.substr(0, slash)));
            row.Set(L"state", look.Class);
            row.Set(L"stateText", state);
            row.Set(L"letter", change == Change::Conflict ? std::wstring(L"!") : state.substr(0, 1));
            return row;
        }

        Value Block(wchar_t const* type, std::wstring text)
        {
            auto block = Value::MakeObject();
            block.Set(L"t", type);
            block.Set(L"text", std::move(text));
            return block;
        }

        bool Same(std::wstring_view a, std::wstring_view b)
        {
            auto sign = [](wchar_t c) { return c == L'/' ? L'\\' : static_cast<wchar_t>(towlower(c)); };
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](wchar_t x, wchar_t y) { return sign(x) == sign(y); });
        }

        bool Counts(Chat::Item const& item)
        {
            return item.Kind == Chat::Kind::Activity && item.State == Chat::State::Done && !Chat::ChangedFile(item).empty();
        }

        std::vector<Render::DiffRow> RowsIn(std::wstring_view diff)
        {
            std::vector<Render::DiffRow> rows;
            int before = 0, after = 0, leftBefore = 0, leftAfter = 0;
            for (auto& line : Render::SplitLines(diff))
            {
                if (leftBefore <= 0 && leftAfter <= 0)
                {
                    // "@@ -12,3 +12,4 @@"; a count of one is left out.
                    if (!line.starts_with(L"@@ -")) continue;
                    auto plus = line.find(L" +");
                    if (plus == std::wstring::npos) continue;
                    auto count = [&](size_t from)
                    {
                        auto end = line.find_first_not_of(L"0123456789", from);
                        return end != std::wstring::npos && line[end] == L',' ? _wtoi(line.c_str() + end + 1) : 1;
                    };
                    before = _wtoi(line.c_str() + 4);
                    after = _wtoi(line.c_str() + plus + 2);
                    leftBefore = count(4);
                    leftAfter = count(plus + 2);
                    if (!rows.empty()) rows.push_back({ L'~' });
                    continue;
                }
                auto kind = line.empty() ? L' ' : line[0];
                if (kind == L'\\') continue;
                if (!line.empty()) line.erase(0, 1);
                if (kind == L'-')
                {
                    rows.push_back({ L'-', before++, 0, std::move(line) });
                    --leftBefore;
                }
                else if (kind == L'+')
                {
                    rows.push_back({ L'+', 0, after++, std::move(line) });
                    --leftAfter;
                }
                else
                {
                    rows.push_back({ L' ', before++, after++, std::move(line) });
                    --leftBefore;
                    --leftAfter;
                }
            }
            return rows;
        }
    }

    std::wstring FilesText(int count, Say const& say) { return Counted(say, L"Files", count); }

    std::wstring SyncText(Status const& status, Say const& say)
    {
        std::wstring text;
        if (status.Ahead) text = Counted(say, L"ToPush", status.Ahead);
        if (status.Behind) text += (text.empty() ? L"" : L" \x00B7 ") + Counted(say, L"ToPull", status.Behind);
        return text;
    }

    Value FileRows(std::vector<File> const& files, int total, std::wstring_view within, Say const& say)
    {
        auto view = Value::MakeObject();
        auto rows = Value::MakeArray();
        int added = 0, removed = 0;
        for (auto const& file : files)
        {
            auto shown = file.Path.starts_with(within) ? file.Path.substr(within.size()) : file.Path;
            auto row = Row(file.Path, shown, file.Is, say);
            if (!file.From.empty()) row.Set(L"tip", say(L"GitWas", { Chat::Visible(file.From) }));
            row.Set(L"staged", file.Staged);
            if (file.Counted && !file.Binary) row.Set(L"size", Lines(file.Added, file.Removed));
            added += file.Added;
            removed += file.Removed;
            rows.Append(row);
        }
        auto count = (std::max)(total, static_cast<int>(files.size()));
        view.Set(L"files", rows);
        if (count) view.Set(L"summary", Counted(say, L"Changed", count));
        // The lines of only some of them would look like those of all.
        if (count > static_cast<int>(files.size())) view.Set(L"more", say(L"GitFirst", { std::to_wstring(files.size()) }));
        else view.Set(L"size", Lines(added, removed));
        return view;
    }

    Value CommitRows(std::vector<Commit> const& commits, double now, Say const& say, std::wstring const& language)
    {
        auto rows = Value::MakeArray();
        for (auto const& commit : commits)
        {
            auto row = Value::MakeObject();
            row.Set(L"id", commit.Id);
            row.Set(L"title", Chat::Visible(commit.Title));
            row.Set(L"when", Time::Ago(commit.Time, now, say, language));
            if (commit.Files) row.Set(L"files", FilesText(commit.Files, say));
            if (commit.Unpushed) row.Set(L"unpushed", say(L"NotPushed", {}));
            rows.Append(row);
        }
        return rows;
    }

    Value BranchChoices(std::vector<Branch> const& branches, std::wstring const& current, Say const& say)
    {
        auto choices = Value::MakeArray();
        auto choice = [&](std::wstring const& id, std::wstring text)
        {
            auto each = Value::MakeObject();
            each.Set(L"id", id);
            each.Set(L"text", std::move(text));
            choices.Append(each);
        };
        choice(L"", current.empty() ? say(L"GitDetached", {}) : Chat::Visible(current));
        for (auto const& branch : branches)
        {
            if (branch.Remote || branch.Name == current) continue;
            auto text = Chat::Visible(branch.Name);
            if (branch.Ahead > 0) text += L" \x00B7 " + Counted(say, L"ToMerge", branch.Ahead);
            // Where an agent may be at work on it.
            if (!branch.Worktree.empty()) text += L" \x00B7 " + say(L"WorktreeLabel", {});
            choice(branch.Name, std::move(text));
        }
        return choices.Items().size() > 1 ? choices : Value::MakeArray();
    }

    Value DiffBlocks(std::wstring_view diff, std::wstring_view path, Say const& say, bool whole)
    {
        auto blocks = Value::MakeArray();
        auto rows = RowsIn(diff);
        auto most = whole ? MostWhole : MostRows;
        bool cut = rows.size() > most;
        if (cut) rows.resize(most);
        if (rows.empty()) blocks.Append(Block(L"label", say(L"GitNoLines", {})));
        else blocks.Append(Chat::DiffBlock(rows, path));
        if (cut) blocks.Append(Block(L"label", say(L"GitCut", {})));
        return blocks;
    }

    Value NewFileBlocks(std::wstring_view text, std::wstring_view path, Say const& say, bool whole)
    {
        auto rows = Render::Diff(L"", text);
        auto most = whole ? MostWhole : MostRows;
        bool cut = rows.size() > most;
        if (cut) rows.resize(most);
        auto blocks = Value::MakeArray();
        blocks.Append(Chat::DiffBlock(rows, path));
        if (cut) blocks.Append(Block(L"label", say(L"GitCut", {})));
        return blocks;
    }

    Value FileBlocks(std::wstring_view text, std::wstring_view path, Say const& say)
    {
        std::vector<Render::DiffRow> rows;
        bool cut = false;
        for (auto& line : Render::SplitLines(text))
        {
            if (rows.size() == MostWhole) { cut = true; break; }
            rows.push_back({ L' ', 0, static_cast<int>(rows.size()) + 1, std::move(line) });
        }
        // An empty file shows as empty.
        auto blocks = Value::MakeArray();
        blocks.Append(Chat::DiffBlock(rows, path));
        if (cut) blocks.Append(Block(L"label", say(L"GitCut", {})));
        return blocks;
    }

    Value SizeBlocks(long long before, long long after, Say const& say)
    {
        auto blocks = Value::MakeArray();
        blocks.Append(Block(L"label", before < 0 && after < 0 ? say(L"GitNoLines", {})
                                      : before < 0            ? Chat::Bytes(after)
                                      : after < 0             ? say(L"GitSizeWas", { Chat::Bytes(before) })
                                                              : Chat::Bytes(before) + L" \x2192 " + Chat::Bytes(after)));
        return blocks;
    }

    void TakeEdits(std::vector<Edited>& edits, std::vector<Chat::Item> const& items)
    {
        for (auto const& item : items)
        {
            if (!Counts(item)) continue;
            auto path = Chat::ChangedFile(item);
            auto known = std::find_if(edits.begin(), edits.end(), [&](auto const& each) { return Same(each.Path, path); });
            if (known == edits.end())
            {
                known = edits.insert(edits.end(), { path });
                known->New = item.Name == L"Write" && Json::TextOf(item.Output, L"type") == L"create";
            }
            auto rows = Chat::ChangeOf(item.Name, item.Input, item.Output);
            known->Added += Render::Added(rows);
            known->Removed += Render::Removed(rows);
        }
    }

    void TakeEditBlocks(Value& blocks, std::vector<Chat::Item> const& items, std::wstring_view path)
    {
        for (auto const& item : items)
            if (Counts(item) && Same(Chat::ChangedFile(item), path)) blocks.Append(Chat::DiffBlock(Chat::ChangeOf(item.Name, item.Input, item.Output), path));
    }

    Value EditRows(std::vector<Edited> const& edits, std::wstring_view folder, Say const& say)
    {
        auto view = Value::MakeObject();
        auto rows = Value::MakeArray();
        int added = 0, removed = 0;
        for (auto const& edit : edits)
        {
            auto shown = Chat::ShortPath(edit.Path, folder);
            std::replace(shown.begin(), shown.end(), L'\\', L'/');
            auto row = Row(edit.Path, shown, edit.New ? Change::New : Change::Modified, say);
            row.Set(L"size", Lines(edit.Added, edit.Removed));
            added += edit.Added;
            removed += edit.Removed;
            rows.Append(row);
        }
        view.Set(L"files", rows);
        if (!edits.empty()) view.Set(L"summary", Counted(say, L"Changed", static_cast<int>(edits.size())));
        view.Set(L"size", Lines(added, removed));
        return view;
    }

    Value TurnChanges(std::vector<Chat::Item const*> const& items, bool from, bool over, Chat::Setting const& setting)
    {
        struct File
        {
            Edited Is;
            Value Members{ Value::MakeArray() };
        };
        std::vector<File> files;
        size_t edits = 0;
        std::wstring turn;
        auto all = Value::MakeArray();
        auto end = [&](std::wstring const& before)
        {
            // One change alone has just been seen.
            if (from && edits > 1)
            {
                auto list = Value::MakeArray();
                int added = 0, removed = 0;
                for (auto const& file : files)
                {
                    added += file.Is.Added;
                    removed += file.Is.Removed;
                    auto name = Chat::FileName(file.Is.Path);
                    auto where = file.Is.Path.substr(0, file.Is.Path.size() - (std::min)(file.Is.Path.size(), name.size() + 1));
                    auto const& folder = setting.Folder;
                    if (!folder.empty() && Same(std::wstring_view(where).substr(0, folder.size()), folder)) where = where.substr((std::min)(where.size(), folder.size() + 1));
                    auto each = Value::MakeObject();
                    each.Set(L"name", Chat::Visible(name));
                    each.Set(L"where", Chat::Visible(where));
                    each.Set(L"path", file.Is.Path);
                    each.Set(L"added", file.Is.Added);
                    each.Set(L"removed", file.Is.Removed);
                    each.Set(L"members", file.Members);
                    list.Append(each);
                }
                auto line = Value::MakeObject();
                line.Set(L"id", L"changes:" + turn);
                line.Set(L"before", before);
                line.Set(L"line", setting.Say(files.size() == 1 ? L"ChangedOne" : L"ChangedMany", { std::to_wstring(files.size()) }));
                line.Set(L"added", added);
                line.Set(L"removed", removed);
                line.Set(L"files", list);
                all.Append(line);
            }
            files.clear();
            edits = 0;
        };
        for (auto item : items)
        {
            if (item->Removed) continue;
            if (item->Kind == Chat::Kind::User && item->Parent.empty())
            {
                end(item->Id);
                from = true;
                turn = item->Id;
            }
            if (!Counts(*item)) continue;
            auto path = Chat::ChangedFile(*item);
            auto known = std::find_if(files.begin(), files.end(), [&](auto const& each) { return Same(each.Is.Path, path); });
            if (known == files.end())
            {
                files.push_back({});
                known = files.end() - 1;
                known->Is.Path = path;
            }
            auto rows = Chat::ChangeOf(item->Name, item->Input, item->Output);
            known->Is.Added += Render::Added(rows);
            known->Is.Removed += Render::Removed(rows);
            known->Members.Append(item->Id);
            ++edits;
        }
        if (over) end({});
        return all;
    }
}
