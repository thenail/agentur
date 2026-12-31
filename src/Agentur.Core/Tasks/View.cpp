#include "pch.h"
#include "Tasks/View.h"
#include "Tasks/Net.h"
#include "Times.h"
#include "Render/Markdown.h"
#include <algorithm>

namespace Agentur::Core::Tasks
{
    namespace
    {
        using Chat::Say;
        using Json::Value;

        bool Same(std::wstring_view a, std::wstring_view b)
        {
            return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
        }

        std::wstring Counted(Say const& say, wchar_t const* key, size_t count)
        {
            return say((std::wstring(key) + (count == 1 ? L"One" : L"Many")).c_str(), { std::to_wstring(count) });
        }

        /// High first, then medium, those that say nothing, and low.
        int Weight(Task const& task)
        {
            return Same(task.Priority, L"high") ? 0 : Same(task.Priority, L"medium") ? 1 : Same(task.Priority, L"low") ? 3 : 2;
        }

        /// By where they were put, and then by number: 9 before 10.
        bool Before(Task const& a, Task const& b)
        {
            if (a.Ordinal != b.Ordinal) return !b.Ordinal || (a.Ordinal && *a.Ordinal < *b.Ordinal);
            auto order = CompareStringEx(LOCALE_NAME_INVARIANT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.Id.c_str(), -1, b.Id.c_str(), -1, nullptr, nullptr, 0);
            return order == CSTR_LESS_THAN || (order == CSTR_EQUAL && a.File < b.File);
        }

        /// The small button that begins with it.
        void CanStart(Value& row, Task const& what, std::wstring const& text)
        {
            auto tool = Value::MakeObject();
            tool.Set(L"key", what.File);
            tool.Set(L"sign", L"start");
            tool.Set(L"text", text);
            auto tools = Value::MakeArray();
            tools.Append(tool);
            row.Set(L"tools", tools);
        }

        Value Row(Board const& board, Task const& task, Say const& say)
        {
            auto row = Value::MakeObject();
            row.Set(L"key", task.File);
            if (!task.Understood)
            {
                row.Set(L"title", Chat::Visible(Chat::FileName(task.File)));
                row.Set(L"end", say(L"TaskUnread", {}));
                return row;
            }
            row.Set(L"title", Chat::Visible(task.Title));
            if (board.IsDone(task)) return row;
            CanStart(row, task, say(L"TaskStart", {}));

            std::wstring end;
            auto add = [&](std::wstring const& text) { end += (end.empty() ? L"" : L" \x00B7 ") + text; };
            if (board.IsAtWork(task))
            {
                row.Set(L"dot", L"good");
                row.Set(L"dotText", Chat::Visible(task.Status));
                // One of several steps: which one is not told by the dot.
                if (board.Statuses.size() > 3) add(Chat::Visible(task.Status));
            }
            if (Weight(task) == 0) add(say(L"TaskHigh", {}));
            if (board.WaitsFor(task).empty())
            {
                auto met = std::count_if(task.Criteria.begin(), task.Criteria.end(), [](auto const& each) { return each.Met; });
                if (met) add(std::to_wstring(met) + L"/" + std::to_wstring(task.Criteria.size()));
            }
            if (!end.empty()) row.Set(L"end", end);
            return row;
        }

        /// A draft is not a task yet.
        bool IsDraft(Task const& task) { return task.Understood && Same(task.Status, L"Draft"); }

        std::wstring Titles(std::vector<Task const*> const& tasks)
        {
            std::wstring all;
            for (auto each : tasks) all += (all.empty() ? L"" : L", ") + Chat::Visible(each->Title);
            return all;
        }

        /// At work, can be started, waits for another.
        int Place(Board const& board, Net const& net, size_t i) { return board.IsAtWork(*net.All[i]) ? 0 : net.Needs[i].empty() ? 1 : 2; }

        /// Those that are left, in the order to take them.
        std::vector<size_t> ToTake(Board const& board, Net const& net)
        {
            std::vector<size_t> tasks;
            for (size_t i = 0; i < net.All.size(); ++i)
                if (!IsDraft(*net.All[i])) tasks.push_back(i);
            std::sort(tasks.begin(), tasks.end(), [&](size_t a, size_t b)
            {
                auto const& ta = *net.All[a];
                auto const& tb = *net.All[b];
                auto pa = Place(board, net, a), pb = Place(board, net, b);
                if (pa != pb) return pa < pb;
                // What waits comes after what it waits for.
                if (pa == 2 && net.Level[a] != net.Level[b]) return net.Level[a] < net.Level[b];
                if (Weight(ta) != Weight(tb)) return Weight(ta) < Weight(tb);
                return Before(ta, tb);
            });
            return tasks;
        }

        Task const* FeatureOf(Board const& board, Task const& task)
        {
            if (task.Milestone.empty()) return nullptr;
            for (auto const& each : board.Milestones)
                if (Same(each.Id, task.Milestone) || Same(each.Title, task.Milestone)) return &each;
            return nullptr;
        }

        /// A feature with what is left of it.
        struct Feature
        {
            /// None for those that are a part of no feature.
            Task const* Is{ nullptr };
            std::vector<size_t> Tasks;
        };

        /// Those that are left, in the order to take them; or the features
        /// they are parts of, when there are any.
        void Left(Value& group, Board const& board, std::vector<Task const*> const& unread, Say const& say)
        {
            Net net(board);
            auto tasks = ToTake(board, net);
            auto place = [&](size_t i) { return Place(board, net, i); };
            auto draw = [&](size_t i)
            {
                auto row = Row(board, *net.All[i], say);
                if (place(i) == 2) row.Set(L"dim", true);
                if (!net.Needs[i].empty())
                {
                    std::vector<Task const*> needs;
                    for (auto each : net.Needs[i]) needs.push_back(net.All[each]);
                    row.Set(L"waits", say(L"TaskWaitsFor", {}) + L": " + Titles(needs));
                }
                return row;
            };

            auto milestoneOf = [&](Task const& task) { return FeatureOf(board, task); };
            std::vector<Feature> features;
            for (auto const& each : board.Milestones) features.push_back({ &each, {} });
            std::sort(features.begin(), features.end(), [](auto const& a, auto const& b) { return Before(*a.Is, *b.Is); });
            features.push_back({});
            for (auto i : tasks)
            {
                auto its = milestoneOf(*net.All[i]);
                std::find_if(features.begin(), features.end(), [&](auto const& each) { return each.Is == its; })->Tasks.push_back(i);
            }

            auto rows = Value::MakeArray();
            // None of them is in one.
            if (features.back().Tasks.size() == tasks.size())
            {
                for (auto i : tasks) rows.Append(draw(i));
                for (auto each : unread) rows.Append(Row(board, *each, say));
                group.Set(L"rows", rows);
                return;
            }
            auto waits = [&](Feature const& each) { return each.Is && std::all_of(each.Tasks.begin(), each.Tasks.end(), [&](size_t i) { return place(i) == 2; }); };
            std::stable_sort(features.begin(), features.end() - 1, [&](auto const& a, auto const& b) { return waits(a) < waits(b); });
            auto all = Value::MakeArray();
            for (auto const& each : features)
            {
                auto count = each.Tasks.size() + (each.Is ? 0 : unread.size());
                if (!count) continue;
                auto one = Value::MakeObject();
                one.Set(L"key", each.Is ? each.Is->File : L"other " + board.Milestones.front().File);
                one.Set(L"title", each.Is ? Chat::Visible(each.Is->Title) : say(L"PageOther", {}));
                one.Set(L"end", Counted(say, L"FeatureLeft", count));
                auto parts = Value::MakeArray();
                for (auto i : each.Tasks)
                {
                    parts.Append(draw(i));
                    if (place(i)) continue;
                    one.Set(L"dot", L"good");
                    one.Set(L"dotText", Chat::Visible(net.All[i]->Status));
                }
                if (!each.Is)
                    for (auto file : unread) parts.Append(Row(board, *file, say));
                if (waits(each))
                {
                    one.Set(L"dim", true);
                    // The features that hold it up, or tasks that are in none.
                    std::vector<Task const*> needs;
                    for (auto i : each.Tasks)
                        for (auto need : net.Needs[i])
                        {
                            auto its = milestoneOf(*net.All[need]);
                            if (its == each.Is) continue;
                            if (!its) its = net.All[need];
                            if (std::find(needs.begin(), needs.end(), its) == needs.end()) needs.push_back(its);
                        }
                    if (!needs.empty()) one.Set(L"waits", say(L"TaskWaitsFor", {}) + L": " + Titles(needs));
                }
                one.Set(L"rows", parts);
                if (each.Is) CanStart(one, *each.Is, say(L"FeatureStart", {}));
                all.Append(one);
            }
            group.Set(L"rows", rows);
            group.Set(L"features", all);
        }

        Value Block(wchar_t const* type, wchar_t const* field, Value value)
        {
            auto block = Value::MakeObject();
            block.Set(L"t", type);
            block.Set(field, std::move(value));
            return block;
        }
    }

    Value Group(Board const& board, Say const& say)
    {
        std::vector<Task const*> unread;
        for (auto const& task : board.Tasks)
            if (!task.Understood) unread.push_back(&task);
        std::sort(unread.begin(), unread.end(), [](auto a, auto b) { return Before(*a, *b); });
        auto group = Value::MakeObject();
        Left(group, board, unread, say);
        return group;
    }

    Value History(Board const& board, Say const& say, double now, std::wstring const& language)
    {
        struct Entry
        {
            double Time{ 0 };
            /// The feature, when all of it is done.
            Task const* Whole{ nullptr };
            std::vector<Task const*> Done;
        };
        std::vector<Entry> entries;
        std::set<Task const*> open;
        for (auto const& task : board.Tasks)
            if (task.Understood && !IsDraft(task) && !board.IsDone(task)) open.insert(FeatureOf(board, task));
        std::map<Task const*, size_t> wholes;
        for (auto const& task : board.Tasks)
        {
            if (!task.Understood || IsDraft(task) || !board.IsDone(task)) continue;
            auto its = FeatureOf(board, task);
            if (!its || open.contains(its)) entries.push_back({ task.Since, nullptr, { &task } });
            else
            {
                auto [at, fresh] = wholes.emplace(its, entries.size());
                if (fresh) entries.push_back({ 0, its, {} });
                auto& whole = entries[at->second];
                // It was finished with the last of them.
                whole.Time = (std::max)(whole.Time, task.Since);
                whole.Done.push_back(&task);
            }
        }
        auto later = [](Task const* a, Task const* b) { return a->Since != b->Since ? a->Since > b->Since : Before(*b, *a); };
        for (auto& each : entries) std::sort(each.Done.begin(), each.Done.end(), later);
        std::sort(entries.begin(), entries.end(), [&](auto const& a, auto const& b) { return a.Time != b.Time ? a.Time > b.Time : later(a.Done.front(), b.Done.front()); });

        auto groups = Value::MakeArray();
        std::wstring day;
        double time = 0;
        auto features = Value::MakeArray(), rows = Value::MakeArray();
        auto close = [&]
        {
            if (rows.Items().empty() && features.Items().empty()) return;
            auto group = Value::MakeObject();
            group.Set(L"name", day);
            group.Set(L"time", time);
            group.Set(L"features", features);
            group.Set(L"rows", rows);
            groups.Append(group);
            features = Value::MakeArray();
            rows = Value::MakeArray();
        };
        for (auto const& each : entries)
        {
            auto its = each.Time > 0 ? Time::Day(each.Time, now, say, language) : say(L"PageOther", {});
            if (its != day)
            {
                close();
                time = each.Time;
            }
            day = its;
            if (!each.Whole)
            {
                auto row = Row(board, *each.Done.front(), say);
                if (auto feature = FeatureOf(board, *each.Done.front())) row.Set(L"end", Chat::Visible(feature->Title));
                rows.Append(row);
                continue;
            }
            auto one = Value::MakeObject(), parts = Value::MakeArray();
            for (auto task : each.Done) parts.Append(Row(board, *task, say));
            one.Set(L"key", each.Whole->File);
            one.Set(L"title", Chat::Visible(each.Whole->Title));
            one.Set(L"end", Counted(say, L"TasksDone", each.Done.size()));
            one.Set(L"rows", parts);
            features.Append(one);
        }
        close();
        return groups;
    }

    Value Details(Board const& board, Task const& task, Say const& say)
    {
        auto details = Value::MakeObject();
        auto blocks = Value::MakeArray();
        if (!task.Description.empty()) blocks.Append(Block(L"html", L"html", Render::MarkdownToHtml(task.Description)));
        if (!task.Criteria.empty())
        {
            blocks.Append(Block(L"label", L"text", say(L"TaskCriteria", {})));
            auto items = Value::MakeArray();
            for (auto const& each : task.Criteria)
            {
                auto item = Value::MakeObject();
                item.Set(L"text", Chat::Visible(each.Text));
                item.Set(L"on", each.Met);
                items.Append(item);
            }
            blocks.Append(Block(L"checks", L"items", items));
        }
        if (auto waits = board.IsDone(task) ? std::vector<Task const*>() : board.WaitsFor(task); !waits.empty())
        {
            blocks.Append(Block(L"label", L"text", say(L"TaskWaitsFor", {})));
            auto items = Value::MakeArray();
            for (auto each : waits)
            {
                auto item = Value::MakeArray();
                item.Append(Block(L"text", L"text", Chat::Visible(each->Title)));
                items.Append(item);
            }
            blocks.Append(Block(L"list", L"items", items));
        }
        details.Set(L"blocks", blocks);
        details.Set(L"link", task.Understood ? Chat::Visible(task.Id) : say(L"GitOpenFile", {}));
        return details;
    }

    std::wstring MessageForFeature(Board const& board, Task const& feature, Say const& say)
    {
        Net net(board);
        std::wstring list;
        for (auto i : ToTake(board, net))
            if (auto const& task = *net.All[i]; FeatureOf(board, task) == &feature) list += L"- " + Chat::Visible(task.Id) + L": " + Chat::Visible(task.Title) + L"\n";
        return say(L"FeatureMessage", { Chat::Visible(feature.Title) }) + L"\n\n" + list + L"\n" + say(L"FeatureMessageHow", {});
    }

    std::wstring MessageFor(Task const& task, Say const& say) { return say(L"TaskMessage", { Chat::Visible(task.Id), Chat::Visible(task.Title) }); }
}
