#include "pch.h"
#include "Ui/MainModel.h"
#include "Agents/Agent.h"
#include "Central.h"
#include "Git/View.h"
#include "Times.h"
#include <algorithm>
#include <limits>

namespace Agentur::Core::Ui
{
    using Json::IsSet;
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        double Number(Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(0) : 0;
        }

        std::wstring Name(std::wstring const& folder)
        {
            auto name = Chat::FileName(folder);
            return name.empty() ? folder : name; // C:\ itself
        }
    }

    Value Project::ToJson() const
    {
        auto value = Value::MakeObject();
        value.Set(L"id", static_cast<double>(Id));
        value.Set(L"folder", Folder);
        value.Set(L"position", Position);
        value.Set(L"closed", Closed);
        value.Set(L"hidden", Hidden);
        value.Set(L"gone", Gone);
        value.Set(L"cpuLimit", CpuLimit);
        value.Set(L"memoryLimit", MemoryLimit);
        value.Set(L"fullSpeed", FullSpeed);
        value.Set(L"folders", FoldersToJson(Folders));
        value.Set(L"instructions", Instructions);
        return value;
    }

    Project Project::FromJson(Value const& value)
    {
        return { static_cast<long long>(Number(value, L"id")), TextOf(value, L"folder"), static_cast<int>(Number(value, L"position")),
                 IsSet(value, L"closed"), IsSet(value, L"hidden"), IsSet(value, L"gone"),
                 static_cast<int>(Number(value, L"cpuLimit")), static_cast<int>(Number(value, L"memoryLimit")), IsSet(value, L"fullSpeed"),
                 FoldersFromJson(value.Find(L"folders")), TextOf(value, L"instructions") };
    }

    Value FoldersToJson(std::vector<std::wstring> const& folders)
    {
        auto all = Value::MakeArray();
        for (auto const& each : folders) all.Append(each);
        return all;
    }

    std::vector<std::wstring> FoldersFromJson(Value const* value)
    {
        std::vector<std::wstring> folders;
        if (value)
            for (auto const& each : value->Items())
                if (auto text = each.AsString(); text && !text->empty()) folders.push_back(*text);
        return folders;
    }

    Showing MainModel::StateOf(Value const& conversation)
    {
        auto state = TextOf(conversation, L"state");
        if (state == L"waiting") return Showing::Waiting;
        if (state == L"working") return Showing::Working;
        if (state == L"queued") return Showing::Queued;
        if (IsSet(conversation, L"elsewhereWaits")) return Showing::Waiting;
        if (IsSet(conversation, L"elsewhereWorks")) return Showing::Working;
        if (IsSet(conversation, L"failed")) return Showing::Failed;
        if (state == L"background") return Showing::Background;
        return Showing::Idle;
    }

    static Sign SignOf(Value const& conversation)
    {
        switch (MainModel::StateOf(conversation))
        {
        case Showing::Waiting: return Sign::Waiting;
        case Showing::Working: return Sign::Working;
        case Showing::Queued: return Sign::Queued;
        case Showing::Failed: return Sign::Failed;
        case Showing::Background: return IsSet(conversation, L"unread") ? Sign::Unread : Sign::Background;
        default: return IsSet(conversation, L"unread") ? Sign::Unread : Sign::None;
        }
    }

    static wchar_t const* WordFor(Sign sign)
    {
        switch (sign)
        {
        case Sign::Waiting: return L"StateWaiting";
        case Sign::Working: return L"StateWorking";
        case Sign::Queued: return L"StateQueued";
        case Sign::Failed: return L"StateFailed";
        case Sign::Unread: return L"SpokenUnread";
        case Sign::Background: return L"StateBackground";
        default: return nullptr;
        }
    }

    std::vector<std::wstring> MainModel::Older(std::wstring const& id) const
    {
        std::vector<std::wstring> older;
        auto speaking = Speaking();
        auto all = Everything(speaking);
        auto it = std::find_if(all.begin(), all.end(), [&](auto each) { return TextOf(*each, L"id") == id; });
        if (it == all.end()) return older;
        auto project = Number(**it, L"project");
        auto used = Number(**it, L"used");
        for (auto one : all)
        {
            auto const& each = *one;
            if (Number(each, L"project") != project || Number(each, L"used") >= used) continue;
            if (IsSet(each, L"hidden") || IsSet(each, L"pinned") || TextOf(each, L"title").empty()) continue;
            if (auto state = StateOf(each); state != Showing::Idle && state != Showing::Failed) continue;
            older.push_back(TextOf(each, L"id"));
        }
        return older;
    }

    std::vector<Value> MainModel::Speaking() const
    {
        std::vector<Value> all;
        if (!m_terminals) return all;
        for (auto const& terminal : *m_terminals)
        {
            auto id = TextOf(terminal, L"id");
            Value const* chat = nullptr;
            if (m_conversations)
                for (auto const& each : *m_conversations)
                    if (TextOf(each, L"terminal") == id && !TextOf(each, L"title").empty()) chat = &each;
            auto state = chat ? StateOf(*chat) : Showing::Idle;
            auto one = Value::MakeObject();
            one.Set(L"shell", true);
            one.Set(L"id", id);
            one.Set(L"project", Number(terminal, L"project"));
            one.Set(L"title", TextOf(terminal, L"name"));
            one.Set(L"used", (std::max)(Number(terminal, L"used"), chat ? Number(*chat, L"used") : 0));
            one.Set(L"pinned", IsSet(terminal, L"pinned"));
            one.Set(L"hidden", IsSet(terminal, L"hidden"));
            one.Set(L"unread", chat && IsSet(*chat, L"unread"));
            one.Set(L"unstarted", IsSet(terminal, L"failed"));
            one.Set(L"failed", IsSet(terminal, L"failed") || state == Showing::Failed);
            one.Set(L"runs", IsSet(terminal, L"busy"));
            one.Set(L"state", state == Showing::Waiting ? L"waiting" : state == Showing::Working ? L"working" : state == Showing::Queued ? L"queued"
                              : IsSet(terminal, L"busy") || state == Showing::Background ? L"background" : L"");
            if (chat) one.Set(L"doing", TextOf(*chat, L"doing"));
            all.push_back(std::move(one));
        }
        return all;
    }

    std::vector<Value const*> MainModel::Everything(std::vector<Value> const& speaking) const
    {
        std::vector<Value const*> all;
        if (m_conversations)
            for (auto const& each : *m_conversations)
            {
                auto terminal = TextOf(each, L"terminal");
                if (terminal.empty() || std::none_of(speaking.begin(), speaking.end(), [&](auto const& one) { return TextOf(one, L"id") == terminal; })) all.push_back(&each);
            }
        for (auto const& each : speaking) all.push_back(&each);
        return all;
    }

    std::vector<MainModel::Sorted> MainModel::Sort(std::vector<Value const*> const& everything, double now) const
    {
        std::vector<Sorted> all;
        for (auto const& project : m_projects)
        {
            if (project.Hidden || Central::Is(project.Folder)) continue;
            Sorted sorted{ &project };
            for (auto each : everything)
                if (static_cast<long long>(Number(*each, L"project")) == project.Id && !IsSet(*each, L"hidden"))
                {
                    // The new one only while it is on show.
                    bool blank = TextOf(*each, L"title").empty();
                    if (blank && (m_selected.empty() || TextOf(*each, L"id") != m_selected)) continue;
                    sorted.Conversations.push_back(each);
                    if (!blank) sorted.Latest = (std::max)(sorted.Latest, Number(*each, L"used"));
                }
            bool selected = std::any_of(sorted.Conversations.begin(), sorted.Conversations.end(), [&](auto c) { return TextOf(*c, L"id") == m_selected; });
            bool busy = std::any_of(sorted.Conversations.begin(), sorted.Conversations.end(), [&](auto c) { return StateOf(*c) != Showing::Idle || IsSet(*c, L"pinned"); });
            sorted.Old = !selected && !busy && !project.Position && now - sorted.Latest > Recent;
            // Nothing to show, and nobody asked for it.
            if (sorted.Conversations.empty() && !project.Position) continue;
            std::stable_sort(sorted.Conversations.begin(), sorted.Conversations.end(), [](auto a, auto b)
            {
                auto order = [](Value const& c) { return TextOf(c, L"title").empty() ? -1 : StateOf(c) == Showing::Waiting ? 0 : IsSet(c, L"pinned") ? 1 : 2; };
                if (order(*a) != order(*b)) return order(*a) < order(*b);
                return Number(*a, L"used") > Number(*b, L"used");
            });
            all.push_back(std::move(sorted));
        }
        // The favorites as the user placed them, and then by name.
        std::stable_sort(all.begin(), all.end(), [](Sorted const& a, Sorted const& b)
        {
            auto place = [](Sorted const& each) { return each.Project->Position > 0 ? each.Project->Position : (std::numeric_limits<int>::max)(); };
            if (place(a) != place(b)) return place(a) < place(b);
            return Earlier(Name(a.Project->Folder), Name(b.Project->Folder));
        });
        return all;
    }

    std::vector<Row> MainModel::Rows(double now, Chat::Say const& say, std::wstring const& language) const
    {
        std::vector<Row> rows;
        auto make = [&](Value const& each, long long under, bool several)
        {
            Row row;
            row.Id = TextOf(each, L"id");
            row.Under = under;
            row.Title = TextOf(each, L"title");
            if (row.Title.empty())
            {
                // Nothing said yet: no time, no state, nothing to hide.
                row.Blank = true;
                row.Title = row.Tip = row.Spoken = say(L"NewConversation", {});
                return row;
            }
            bool shell = IsSet(each, L"shell");
            if (shell) row.Is = Row::Kind::Terminal;
            row.State = StateOf(each);
            row.Pinned = IsSet(each, L"pinned");
            row.Bold = IsSet(each, L"unread") && row.State != Showing::Working && row.State != Showing::Waiting && row.State != Showing::Queued;
            row.Shows = SignOf(each);
            auto doing = TextOf(each, L"doing");
            switch (row.State)
            {
            case Showing::Waiting: row.Second = say(L"StateWaiting", {}); break;
            case Showing::Working: row.Second = doing.empty() ? say(L"StateWorking", {}) : doing; break;
            case Showing::Queued: row.Second = say(L"StateQueued", {}); break;
            case Showing::Failed: row.Second = say(IsSet(each, L"unstarted") ? L"TerminalFailed" : L"StateFailed", {}); break;
            case Showing::Background: row.Second = say(IsSet(each, L"runs") ? L"TerminalBusy" : L"StateBackground", {}); break;
            case Showing::Idle:
                row.Second = IsSet(each, L"elsewhere") ? say(L"StateElsewhere", {}) : Time::Ago(Number(each, L"used"), now, say, language);
                break;
            }
            // Which agent is not on the row, where the title needs the room: only in the tip and for Narrator.
            auto agent = several && !shell ? Agents::Of(TextOf(each, L"agent")).Short : std::wstring();
            if (!TextOf(each, L"worktree").empty()) row.Labels.push_back(say(L"WorktreeLabel", {}));
            if (!TextOf(each, L"phone").empty()) row.Labels.push_back(say(L"PhoneTag", {}));
            row.When = Time::Short(Number(each, L"used"), now, say);
            row.Tip = row.Title + L"\n" + (row.Bold ? say(L"UnreadAnswer", {}) + L" \x00B7 " : L"") + row.Second + (agent.empty() ? L"" : L" \x00B7 " + agent);
            row.Spoken = row.Title + L", " + (row.Bold ? say(L"SpokenUnread", {}) + L", " : L"") + row.Second;
            if (!agent.empty()) row.Spoken += L", " + agent;
            for (auto const& label : row.Labels) row.Spoken += L", " + label;
            return row;
        };

        auto speaking = Speaking();
        auto everything = Everything(speaking);
        auto sorted = Sort(everything, now);
        bool old = false, favorites = false;
        auto divide = [&]
        {
            if (!std::exchange(favorites, false)) return;
            Row line;
            line.Is = Row::Kind::Line;
            line.Id = L"favorites";
            rows.push_back(line);
        };
        // What is unread or needs the user, wherever it is: first those that
        // wait, and then the latest.
        std::vector<std::pair<Value const*, std::wstring>> unread;
        for (auto one : everything)
        {
            auto const& each = *one;
            if (IsSet(each, L"hidden") || TextOf(each, L"title").empty()) continue;
            auto sign = SignOf(each);
            bool isNew = IsSet(each, L"unread") && sign != Sign::Working && sign != Sign::Queued;
            if (sign != Sign::Waiting && !isNew && (m_held.empty() || TextOf(each, L"id") != m_held)) continue;
            auto project = std::find_if(m_projects.begin(), m_projects.end(), [&](auto const& p) { return p.Id == static_cast<long long>(Number(each, L"project")); });
            if (project == m_projects.end() || project->Hidden) continue;
            auto name = Central::NameOf(project->Folder, say);
            unread.emplace_back(&each, name.empty() ? project->Folder : name);
        }
        if (!unread.empty())
        {
            std::stable_sort(unread.begin(), unread.end(), [](auto const& a, auto const& b)
            {
                bool x = StateOf(*a.first) == Showing::Waiting, y = StateOf(*b.first) == Showing::Waiting;
                return x != y ? x : Number(*a.first, L"used") > Number(*b.first, L"used");
            });
            Row heading;
            heading.Is = Row::Kind::Heading;
            heading.Id = L"unread";
            heading.Title = heading.Spoken = say(L"Unread", {});
            heading.Unread = true;
            rows.push_back(heading);
            auto more = m_more.find(0);
            int most = First + (more == m_more.end() ? 0 : more->second), shown = 0, left = 0;
            for (auto const& [each, name] : unread)
            {
                if (shown >= most && StateOf(*each) != Showing::Waiting && TextOf(*each, L"id") != m_held)
                {
                    ++left;
                    continue;
                }
                auto row = make(*each, 0, false);
                row.Unread = true;
                row.From = name;
                row.Spoken += L", " + name;
                rows.push_back(row);
                ++shown;
            }
            if (left)
            {
                Row rest;
                rest.Is = Row::Kind::More;
                rest.Id = L"unread";
                rest.Unread = true;
                rest.Title = rest.Spoken = say(L"MoreConversations", { std::to_wstring(left) });
                rows.push_back(rest);
            }
            Row line;
            line.Is = Row::Kind::Line;
            line.Id = L"unread";
            line.Unread = true;
            rows.push_back(line);
        }
        if (m_dragging && (sorted.empty() || sorted.front().Project->Position <= 0))
        {
            Row place;
            place.Is = Row::Kind::Place;
            place.Id = L"favorites";
            place.Title = place.Spoken = say(L"FavoritesHere", {});
            rows.push_back(place);
        }
        for (int pass = 0; pass < 2; ++pass)
        {
            for (auto const& project : sorted)
            {
                if (project.Old != (pass == 1)) continue;
                if (project.Project->Position <= 0) divide();
                if (pass == 1 && !std::exchange(old, true))
                {
                    Row more;
                    more.Is = Row::Kind::MoreProjects;
                    more.Id = L"projects";
                    more.Open = m_old;
                    more.Title = more.Spoken = say(m_old ? L"FewerProjects" : L"MoreProjects", {});
                    rows.push_back(more);
                }
                if (pass == 1 && !m_old) break;

                Row row;
                row.Is = Row::Kind::Project;
                row.Favorite = project.Project->Position > 0;
                favorites = favorites || row.Favorite;
                row.Id = std::to_wstring(project.Project->Id);
                row.Title = Name(project.Project->Folder);
                row.Tip = project.Project->Folder;
                row.Open = !project.Project->Closed;
                row.Gone = project.Project->Gone;
                for (auto each : project.Conversations) row.Waiting += StateOf(*each) == Showing::Waiting;
                if (row.Open) row.Waiting = 0;
                row.Spoken = row.Title;
                if (row.Gone) row.Spoken += L", " + say(L"ProjectGone", {});
                if (auto takes = m_takes.find(project.Project->Id); takes != m_takes.end())
                {
                    row.Takes = takes->second;
                    row.Spoken += L", " + row.Takes;
                }
                if (auto files = m_files.find(project.Project->Id); files != m_files.end() && files->second > 0)
                {
                    row.Files = say(files->second == 1 ? L"FilesOne" : L"FilesMany", { std::to_wstring(files->second) });
                    row.Spoken += L", " + say(files->second == 1 ? L"ChangedOne" : L"ChangedMany", { std::to_wstring(files->second) });
                }
                // Only when there is nothing to commit, which comes first.
                else if (auto apart = m_apart.find(project.Project->Id); apart != m_apart.end())
                {
                    auto const& [now, syncing] = apart->second;
                    if (syncing) row.Sync = row.SyncSaid = say(L"ChoreSyncing", {});
                    else if (now.Ahead || now.Behind)
                    {
                        row.Sync = say(L"ChoreSync", {});
                        if (now.Ahead) row.Sync += L" " + std::to_wstring(now.Ahead) + L"\x2191";
                        if (now.Behind) row.Sync += L" " + std::to_wstring(now.Behind) + L"\x2193";
                        row.SyncSaid = Git::SyncText(now, say);
                    }
                    row.Syncing = syncing;
                    if (!row.SyncSaid.empty()) row.Spoken += L", " + row.SyncSaid;
                }
                if (!row.Open)
                {
                    for (auto each : project.Conversations)
                        if (!TextOf(*each, L"title").empty()) row.Shows = (std::min)(row.Shows, SignOf(*each));
                    // How many need the user is said below.
                    if (auto word = row.Shows == Sign::Waiting ? nullptr : WordFor(row.Shows)) row.Spoken += L", " + say(word, {});
                }
                if (row.Waiting) row.Spoken += L", " + say(row.Waiting == 1 ? L"NeedOne" : L"NeedMany", { std::to_wstring(row.Waiting) });
                rows.push_back(row);
                if (!row.Open)
                {
                    // The new one on show is there all the same, so that the user sees where they are.
                    if (!project.Conversations.empty() && TextOf(*project.Conversations.front(), L"title").empty())
                        rows.push_back(make(*project.Conversations.front(), project.Project->Id, false));
                    continue;
                }

                auto more = m_more.find(project.Project->Id);
                // Which agent matters only among those that have one.
                auto has = [](Value const* c) { return !TextOf(*c, L"title").empty() && !IsSet(*c, L"shell"); };
                auto said = std::find_if(project.Conversations.begin(), project.Conversations.end(), has);
                bool several = std::any_of(said, project.Conversations.end(),
                                           [&](auto c) { return has(c) && TextOf(*c, L"agent") != TextOf(**said, L"agent"); });
                int most = First + (more == m_more.end() ? 0 : more->second), shown = 0, left = 0;
                for (auto each : project.Conversations)
                {
                    bool always = TextOf(*each, L"id") == m_selected || StateOf(*each) <= Showing::Queued;
                    if (shown < most || always)
                    {
                        rows.push_back(make(*each, project.Project->Id, several));
                        rows.back().Gone = row.Gone;
                        ++shown;
                    }
                    else ++left;
                }
                if (left)
                {
                    Row rest;
                    rest.Is = Row::Kind::More;
                    rest.Id = row.Id;
                    rest.Under = project.Project->Id;
                    rest.Title = rest.Spoken = say(L"MoreConversations", { std::to_wstring(left) });
                    rows.push_back(rest);
                }
            }
            divide();
        }
        return rows;
    }

    std::vector<Value const*> MainModel::ForAll() const
    {
        std::vector<Value const*> all;
        auto project = std::find_if(m_projects.begin(), m_projects.end(), [](auto const& each) { return Central::Is(each.Folder); });
        if (project == m_projects.end() || !m_conversations) return all;
        for (auto const& each : *m_conversations)
            if (static_cast<long long>(Number(each, L"project")) == project->Id && !IsSet(each, L"hidden") && !TextOf(each, L"title").empty()) all.push_back(&each);
        return all;
    }

    Row MainModel::AllProjects(Chat::Say const& say) const
    {
        Row row;
        row.Is = Row::Kind::Project;
        row.Tip = Central::Folder();
        for (auto const& each : m_projects)
            if (Central::Is(each.Folder)) row.Id = std::to_wstring(each.Id);
        row.Title = row.Spoken = say(L"AllProjects", {});
        for (auto each : ForAll()) row.Shows = (std::min)(row.Shows, SignOf(*each));
        if (auto word = WordFor(row.Shows)) row.Spoken += L", " + say(word, {});
        return row;
    }

    std::wstring MainModel::LatestForAll() const
    {
        auto all = ForAll();
        auto latest = std::max_element(all.begin(), all.end(), [](auto a, auto b) { return Number(*a, L"used") < Number(*b, L"used"); });
        return latest == all.end() ? std::wstring() : TextOf(**latest, L"id");
    }

    Json::Value MainModel::List(long long project, double now, Chat::Say const& say) const
    {
        std::vector<Json::Value const*> all;
        auto speaking = Speaking();
        for (auto each : Everything(speaking))
            if (static_cast<long long>(Number(*each, L"project")) == project && !IsSet(*each, L"lost") && !TextOf(*each, L"title").empty()) all.push_back(each);
        std::stable_sort(all.begin(), all.end(), [](auto a, auto b) { return Number(*a, L"used") > Number(*b, L"used"); });

        auto groups = Json::Value::MakeArray();
        for (bool hidden : { false, true })
        {
            auto rows = Json::Value::MakeArray();
            for (auto each : all)
            {
                if (IsSet(*each, L"hidden") != hidden) continue;
                auto id = TextOf(*each, L"id");
                auto tools = Json::Value::MakeArray();
                auto tool = [&](wchar_t const* sign, wchar_t const* text)
                {
                    auto one = Json::Value::MakeObject();
                    one.Set(L"key", std::wstring(sign) + L" " + id);
                    one.Set(L"sign", sign);
                    one.Set(L"text", say(text, {}));
                    tools.Append(one);
                };
                if (hidden) tool(L"show", L"ShowOnLeft");
                else tool(L"hide", L"MenuHide");
                tool(L"delete", L"DeleteYes");
                auto row = Json::Value::MakeObject();
                row.Set(L"key", id);
                row.Set(L"title", TextOf(*each, L"title"));
                row.Set(L"end", Time::Short(Number(*each, L"used"), now, say));
                row.Set(L"goes", true);
                row.Set(L"tools", tools);
                rows.Append(row);
            }
            if (rows.Items().empty()) continue;
            auto group = Json::Value::MakeObject();
            if (hidden) group.Set(L"name", say(L"HiddenOnes", {}));
            group.Set(L"rows", rows);
            groups.Append(group);
        }
        return groups;
    }

    bool MainModel::Earlier(std::wstring const& a, std::wstring const& b, wchar_t const* locale)
    {
        return CompareStringEx(locale, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.c_str(), -1, b.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    }

    std::vector<long long> MainModel::Favorites() const
    {
        std::vector<std::pair<int, long long>> placed;
        for (auto const& each : m_projects)
            if (!each.Hidden && each.Position > 0) placed.emplace_back(each.Position, each.Id);
        std::sort(placed.begin(), placed.end());
        std::vector<long long> order;
        for (auto const& [position, id] : placed) order.push_back(id);
        return order;
    }

    std::vector<long long> MainModel::Without(long long project) const
    {
        auto order = Favorites();
        std::erase(order, project);
        return order;
    }

    std::vector<long long> MainModel::Moved(long long project, long long before) const
    {
        auto order = Without(project);
        order.insert(std::find(order.begin(), order.end(), before), project);
        return order;
    }

    std::vector<long long> MainModel::Nudged(long long project, int by) const
    {
        auto order = Favorites();
        auto at = std::find(order.begin(), order.end(), project);
        if (at == order.end()) return order;
        auto index = static_cast<int>(at - order.begin()), to = std::clamp(index + by, 0, static_cast<int>(order.size()) - 1);
        order.erase(at);
        order.insert(order.begin() + to, project);
        return order;
    }

    std::optional<MainModel::Lands> MainModel::Landing(std::vector<Block> const& favorites, double top, double end, double y, long long dragged)
    {
        bool among = std::any_of(favorites.begin(), favorites.end(), [&](auto const& each) { return each.Id == dragged; });
        if (y >= top && y >= end) return among ? std::optional(Lands{ true }) : std::nullopt;
        if (favorites.empty()) return Lands{ false, 0, top };
        size_t at = 0;
        while (y >= top && at < favorites.size() && y >= (favorites[at].Top + favorites[at].Bottom) / 2) ++at;
        if ((at < favorites.size() && favorites[at].Id == dragged) || (at && favorites[at - 1].Id == dragged)) return std::nullopt;
        if (at == favorites.size()) return Lands{ false, 0, favorites.back().Bottom };
        return Lands{ false, favorites[at].Id, (std::max)(top, favorites[at].Top) };
    }
}
