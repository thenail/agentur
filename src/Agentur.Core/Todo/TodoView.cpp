#include "pch.h"
#include "Todo/TodoView.h"
#include "Render/Markdown.h"
#include "Tasks/View.h"
#include "Times.h"

namespace Agentur::Core::Todo
{
    using Chat::Say;
    using Json::Value;

    namespace
    {
        constexpr int Soon = 14;
        constexpr double ShownDone = 7 * 24 * 60 * 60 * 1000.0;

        /// "January 7", in the user's language.
        std::wstring DayText(std::wstring const& due, std::wstring const& language)
        {
            SYSTEMTIME day{};
            day.wYear = static_cast<WORD>(_wtoi(due.substr(0, 4).c_str()));
            day.wMonth = static_cast<WORD>(_wtoi(due.substr(5, 2).c_str()));
            day.wDay = static_cast<WORD>(_wtoi(due.substr(8, 2).c_str()));
            wchar_t how[80]{}, text[80]{};
            return GetLocaleInfoEx(language.c_str(), LOCALE_SMONTHDAY, how, 80) && GetDateFormatEx(language.c_str(), 0, &day, how, text, 80, nullptr) ? text : due;
        }

        /// As names stand in a list.
        int Compared(std::wstring const& a, std::wstring const& b)
        {
            return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.c_str(), -1, b.c_str(), -1, nullptr, nullptr, 0);
        }

        Value Button(std::wstring const& key, wchar_t const* sign, std::wstring const& text)
        {
            auto tool = Value::MakeObject();
            tool.Set(L"key", key);
            tool.Set(L"sign", sign);
            tool.Set(L"text", text);
            return tool;
        }

        bool Before(Item const* a, Item const* b)
        {
            // Those without a day last.
            if (a->Due != b->Due) return b->Due.empty() || (!a->Due.empty() && a->Due < b->Due);
            return a->Number < b->Number;
        }

        Value RowOf(Item const& item, bool withProject, bool withDay, Say const& say, std::wstring const& language)
        {
            auto number = std::to_wstring(item.Number) + L"|" + item.Project;
            auto row = Value::MakeObject();
            row.Set(L"key", L"todo " + number);
            row.Set(L"title", Chat::Visible(item.Title));
            std::wstring end;
            auto add = [&](std::wstring const& text) { end += (end.empty() ? L"" : L" \x00B7 ") + text; };
            if (item.ForUser && item.Done <= 0) add(say(L"TodoYou", {}));
            if (withProject) add(Chat::Visible(Chat::FileName(item.Project)));
            if (withDay && !item.Due.empty()) add(DayText(item.Due, language));
            if (!end.empty()) row.Set(L"end", end);
            auto tools = Value::MakeArray();
            if (item.Done > 0) tools.Append(Button(L"undo " + number, L"undo", say(L"TodoUndo", {})));
            else
            {
                tools.Append(Button(L"start " + number, L"start", say(L"TodoStart", {})));
                tools.Append(Button(L"done " + number, L"done", say(L"TodoDone", {})));
                tools.Append(Button(L"delete " + number, L"delete", say(L"TodoDelete", {})));
            }
            row.Set(L"tools", tools);
            return row;
        }

        /// Those left that are the same in this, in the order they were given.
        std::wstring StepsText(List const& list, Item const& one, auto same)
        {
            std::wstring steps;
            for (auto const& each : list.Items)
                if (each.Done <= 0 && SameFolder(each.Project, one.Project) && same(each)) steps += L"- #" + std::to_wstring(each.Number) + L": " + Chat::Visible(each.Title) + L"\n";
            return steps;
        }

        /// The groups of what is left, late first. For one project nothing says
        /// which it is, and what has no day soon is in Features and Rows.
        struct Left
        {
            Value Groups{ Value::MakeArray() };
            Value Features{ Value::MakeArray() }, Rows{ Value::MakeArray() };
        };

        Value GroupOf(std::wstring const& name, Value features, Value rows)
        {
            auto group = Value::MakeObject();
            group.Set(L"name", name);
            group.Set(L"features", std::move(features));
            group.Set(L"rows", std::move(rows));
            return group;
        }

        Left LeftOf(List const& list, bool one, std::wstring const& today, Say const& say, std::wstring const& language)
        {
            std::vector<Item const*> late, due, soon;
            struct Project
            {
                std::wstring Folder;
                std::vector<Item const*> Items;
            };
            std::vector<Project> projects;
            for (auto const& item : list.Items)
            {
                if (item.Done > 0) continue;
                if (!item.Due.empty())
                    if (auto days = DaysTo(today, item.Due); days <= Soon)
                    {
                        (days < 0 ? late : days == 0 ? due : soon).push_back(&item);
                        continue;
                    }
                auto its = std::find_if(projects.begin(), projects.end(), [&](auto const& each) { return SameFolder(each.Folder, item.Project); });
                if (its == projects.end()) its = projects.insert(projects.end(), { item.Project, {} });
                its->Items.push_back(&item);
            }

            Left left;
            auto plain = [&](std::wstring const& name, std::vector<Item const*>& items, bool withDay)
            {
                if (items.empty()) return;
                auto rows = Value::MakeArray();
                for (auto each : items) rows.Append(RowOf(*each, !one, withDay, say, language));
                left.Groups.Append(GroupOf(name, Value::MakeArray(), rows));
            };
            for (auto items : { &late, &due, &soon }) std::sort(items->begin(), items->end(), Before);
            plain(say(L"TodoLate", {}), late, true);
            plain(say(L"Today", {}), due, false);
            plain(say(L"TodoSoon", {}), soon, true);

            std::sort(projects.begin(), projects.end(), [](auto const& a, auto const& b)
            {
                return Compared(Chat::FileName(a.Folder), Chat::FileName(b.Folder)) == CSTR_LESS_THAN;
            });
            for (auto& project : projects)
            {
                auto features = Value::MakeArray(), rows = Value::MakeArray();
                // One line that opens to its items. start: its button's key.
                auto together = [&](std::wstring const& key, std::wstring const& name, wchar_t const* start, std::vector<Item const*> const& items, bool byFeature)
                {
                    auto parts = Value::MakeArray();
                    for (auto each : items)
                    {
                        auto row = RowOf(*each, false, true, say, language);
                        // Which steps it is one of, when it is pointed at.
                        if (byFeature && !each->Group.empty()) row.Set(L"waits", Chat::Visible(each->Group));
                        parts.Append(row);
                    }
                    auto feature = Value::MakeObject();
                    // Stays the same when its first step is done.
                    feature.Set(L"key", key + project.Folder + L"|" + name);
                    feature.Set(L"title", Chat::Visible(name));
                    feature.Set(L"end", say(items.size() == 1 ? L"FeatureLeftOne" : L"FeatureLeftMany", { std::to_wstring(items.size()) }));
                    feature.Set(L"rows", parts);
                    auto tools = Value::MakeArray();
                    tools.Append(Button(start + std::to_wstring(items.front()->Number) + L"|" + items.front()->Project, L"start", say(L"TodoStartAll", {})));
                    feature.Set(L"tools", tools);
                    features.Append(feature);
                };
                // The parts of the project, by name; what has none yet is
                // after them, as the steps it belongs to.
                std::vector<std::vector<Item const*>> of;
                std::vector<std::vector<Item const*>> steps;
                std::vector<Item const*> single;
                auto put = [](auto& all, Item const* item, auto same)
                {
                    auto its = std::find_if(all.begin(), all.end(), [&](auto const& each) { return same(*each.front(), *item); });
                    if (its == all.end()) all.push_back({ item });
                    else its->push_back(item);
                };
                for (auto item : project.Items)
                {
                    if (!item->Feature.empty()) put(of, item, [](auto const& a, auto const& b) { return SameFeature(a.Feature, b.Feature); });
                    else if (!item->Group.empty()) put(steps, item, [](auto const& a, auto const& b) { return a.Group == b.Group; });
                    else single.push_back(item);
                }
                std::stable_sort(of.begin(), of.end(), [](auto const& a, auto const& b) { return Compared(a.front()->Feature, b.front()->Feature) == CSTR_LESS_THAN; });
                for (auto const& each : of) together(L"feature ", each.front()->Feature, L"start feature ", each, true);
                for (auto const& each : steps) together(L"group ", each.front()->Group, L"start group ", each, false);
                std::sort(single.begin(), single.end(), Before);
                for (auto each : single) rows.Append(RowOf(*each, false, true, say, language));
                if (one)
                {
                    left.Features = features;
                    left.Rows = rows;
                }
                else left.Groups.Append(GroupOf(Chat::Visible(Chat::FileName(project.Folder)), features, rows));
            }
            return left;
        }
    }

    int Pressing(List const& list, std::wstring const& today)
    {
        return static_cast<int>(std::count_if(list.Items.begin(), list.Items.end(), [&](auto const& each) { return each.Done <= 0 && !each.Due.empty() && each.Due <= today; }));
    }

    namespace
    {
        void AddUnread(Value& groups, std::vector<std::wstring> const& unread, bool one, Say const& say)
        {
            for (auto const& folder : unread)
            {
                auto row = Value::MakeObject();
                row.Set(L"key", L"unread 0|" + folder);
                row.Set(L"title", say(L"TodoUnread", {}));
                auto rows = Value::MakeArray();
                rows.Append(row);
                groups.Append(GroupOf(one ? std::wstring() : Chat::Visible(Chat::FileName(folder)), Value::MakeArray(), rows));
            }
        }

        /// The latest first.
        std::vector<Item const*> DoneOf(List const& list)
        {
            std::vector<Item const*> done;
            for (auto const& each : list.Items)
                if (each.Done > 0) done.push_back(&each);
            std::sort(done.begin(), done.end(), [](auto a, auto b) { return a->Done != b->Done ? a->Done > b->Done : a->Number > b->Number; });
            return done;
        }
    }

    Value Page(List const& list, std::wstring const& today, double now, Say const& say, std::wstring const& language, std::vector<std::wstring> const& unread, std::vector<std::wstring> const& bare)
    {
        auto groups = LeftOf(list, false, today, say, language).Groups;
        AddUnread(groups, unread, false, say);
        auto lately = Value::MakeArray();
        for (auto each : DoneOf(list))
            if (now - each->Done < ShownDone) lately.Append(RowOf(*each, true, false, say, language));
        if (!lately.Items().empty()) groups.Append(GroupOf(say(L"TodoDoneLately", {}), Value::MakeArray(), lately));

        auto view = Value::MakeObject();
        if (groups.Items().empty()) view.Set(L"nothing", say(L"TodoNothing", {}));
        if (!bare.empty())
        {
            auto rows = Value::MakeArray();
            for (auto const& folder : bare)
            {
                auto row = Value::MakeObject();
                row.Set(L"key", L"fill 0|" + folder);
                row.Set(L"title", Chat::Visible(Chat::FileName(folder)));
                row.Set(L"goes", true);
                auto tools = Value::MakeArray();
                tools.Append(Button(L"fill 0|" + folder, L"start", say(L"TodoFill", {})));
                row.Set(L"tools", tools);
                rows.Append(row);
            }
            groups.Append(GroupOf(say(L"TodoNoList", {}), Value::MakeArray(), rows));
        }
        view.Set(L"groups", groups);
        return view;
    }

    Value ProjectPage(List const& list, Tasks::Board const* board, std::wstring const& today, double now, Say const& say, std::wstring const& language, std::vector<std::wstring> const& unread)
    {
        auto left = LeftOf(list, true, today, say, language);
        if (board)
        {
            auto tasks = Tasks::Group(*board, say);
            if (auto features = tasks.Find(L"features"))
                for (auto const& each : features->Items()) left.Features.Append(each);
            for (auto const& each : tasks.Find(L"rows")->Items()) left.Rows.Append(each);
        }
        // Below what is due, the others need a name; by themselves they do not.
        if (!left.Features.Items().empty() || !left.Rows.Items().empty())
            left.Groups.Append(GroupOf(left.Groups.Items().empty() ? std::wstring() : say(L"PageOther", {}), left.Features, left.Rows));
        AddUnread(left.Groups, unread, true, say);

        struct Day
        {
            std::wstring Name;
            double Time{ 0 };
            Value Features{ Value::MakeArray() }, Rows{ Value::MakeArray() };
        };
        std::vector<Day> days;
        auto dayOf = [&](std::wstring const& name, double time) -> Day&
        {
            auto its = std::find_if(days.begin(), days.end(), [&](auto const& each) { return each.Name == name; });
            if (its == days.end()) its = days.insert(days.end(), { name });
            its->Time = (std::max)(its->Time, time);
            return *its;
        };
        size_t count = 0;
        for (auto each : DoneOf(list))
        {
            auto row = RowOf(*each, false, false, say, language);
            if (!each->Group.empty()) row.Set(L"end", Chat::Visible(each->Group));
            dayOf(Time::Day(each->Done, now, say, language), each->Done).Rows.Append(row);
            ++count;
        }
        if (board)
        {
            // Named: a loop does not keep what it is given a part of.
            auto past = Tasks::History(*board, say, now, language);
            for (auto const& group : past.Items())
            {
                auto& day = dayOf(TextOf(group, L"name"), group.Find(L"time")->AsNumber().value_or(0));
                for (auto const& each : group.Find(L"features")->Items())
                {
                    day.Features.Append(each);
                    count += each.Find(L"rows")->Items().size();
                }
                for (auto const& each : group.Find(L"rows")->Items())
                {
                    day.Rows.Append(each);
                    ++count;
                }
            }
        }
        std::stable_sort(days.begin(), days.end(), [](auto const& a, auto const& b) { return a.Time > b.Time; });

        auto view = Value::MakeObject();
        if (left.Groups.Items().empty()) view.Set(L"nothing", say(L"TodoNothing", {}));
        view.Set(L"groups", left.Groups);
        if (count)
        {
            auto groups = Value::MakeArray();
            for (auto const& each : days) groups.Append(GroupOf(each.Name, each.Features, each.Rows));
            auto done = Value::MakeObject();
            done.Set(L"key", L"past");
            done.Set(L"title", say(L"History", {}));
            done.Set(L"end", say(count == 1 ? L"TasksDoneOne" : L"TasksDoneMany", { std::to_wstring(count) }));
            done.Set(L"groups", groups);
            view.Set(L"done", done);
        }
        return view;
    }

    Of WhichOf(std::wstring const& key)
    {
        auto bar = key.find(L'|');
        if (bar == std::wstring::npos) return {};
        auto space = key.rfind(L' ', bar);
        return { _wtoi(key.substr(space == std::wstring::npos ? 0 : space + 1).c_str()), key.substr(bar + 1) };
    }

    Value Details(Item const& item)
    {
        auto blocks = Value::MakeArray();
        auto add = [&](std::wstring const& markdown)
        {
            auto block = Value::MakeObject();
            block.Set(L"t", L"html");
            block.Set(L"html", Render::MarkdownToHtml(markdown));
            blocks.Append(block);
        };
        if (!item.Text.empty()) add(item.Text);
        // The line itself may be cut off.
        else
        {
            auto block = Value::MakeObject();
            block.Set(L"t", L"text");
            block.Set(L"text", Chat::Visible(item.Title));
            blocks.Append(block);
        }
        auto details = Value::MakeObject();
        details.Set(L"blocks", blocks);
        return details;
    }

    std::wstring MessageFor(Item const& item, Say const& say)
    {
        auto text = say(L"TodoMessage", { std::to_wstring(item.Number), Chat::Visible(item.Title) });
        if (!item.Text.empty()) text += L"\n\n" + Chat::Visible(item.Text);
        return text;
    }

    std::wstring MessageForGroup(List const& list, Item const& one, Say const& say)
    {
        auto steps = StepsText(list, one, [&](Item const& each) { return each.Group == one.Group; });
        return say(L"TodoMessageAll", { Chat::Visible(one.Group) }) + L"\n\n" + steps + L"\n" + say(L"TodoMessageHow", {});
    }

    std::wstring MessageForFeature(List const& list, Item const& one, Say const& say)
    {
        auto steps = StepsText(list, one, [&](Item const& each) { return SameFeature(each.Feature, one.Feature); });
        return say(L"TodoMessageAll", { Chat::Visible(one.Feature) }) + L"\n\n" + steps + L"\n" + say(L"TodoMessageHow", {});
    }

    bool SameFeature(std::wstring const& a, std::wstring const& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; }
}
