#include "pch.h"
#include "Usage/Tokens.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>

namespace Agentur::Core::Usage
{
    using Json::TextOf;
    using Json::Value;
    using Date = std::chrono::year_month_day;

    namespace
    {
        double Number(Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(0) : 0;
        }

        Date Read(std::wstring const& day)
        {
            int y = 0, m = 0, d = 0;
            if (swscanf_s(day.c_str(), L"%d-%d-%d", &y, &m, &d) != 3) return {};
            return Date{ std::chrono::year(y), std::chrono::month(m), std::chrono::day(d) };
        }

        Date DayOf(double time)
        {
            auto seconds = static_cast<time_t>(time / 1000);
            tm local{};
            localtime_s(&local, &seconds);
            return Date{ std::chrono::year(local.tm_year + 1900), std::chrono::month(local.tm_mon + 1), std::chrono::day(local.tm_mday) };
        }

        std::wstring Written(Date date, bool month, std::wstring const& language)
        {
            SYSTEMTIME system{};
            system.wYear = static_cast<WORD>(static_cast<int>(date.year()));
            system.wMonth = static_cast<WORD>(static_cast<unsigned>(date.month()));
            system.wDay = static_cast<WORD>(static_cast<unsigned>(date.day()));
            wchar_t text[80]{};
            if (month) GetDateFormatEx(language.c_str(), DATE_YEARMONTH, &system, nullptr, text, 80, nullptr);
            else
            {
                // Windows does not take DATE_MONTHDAY here.
                wchar_t format[80]{};
                GetLocaleInfoEx(language.c_str(), LOCALE_SMONTHDAY, format, 80);
                GetDateFormatEx(language.c_str(), 0, &system, format, text, 80, nullptr);
            }
            return text;
        }

        std::wstring EffortName(std::wstring const& level, Chat::Say const& say)
        {
            constexpr std::pair<wchar_t const*, wchar_t const*> known[]{ { L"low", L"EffortLow" }, { L"medium", L"EffortMedium" },
                { L"high", L"EffortHigh" }, { L"xhigh", L"EffortXhigh" }, { L"max", L"EffortMax" } };
            for (auto const& [value, key] : known)
                if (level == value) return say(key, {});
            return level.empty() ? L"\x2013" : Chat::Humanize(level);
        }

        struct Sum
        {
            double Input{ 0 }, Cached{ 0 }, Output{ 0 };
            void Add(Tokens const& t)
            {
                Input += t.Input;
                Cached += t.Cached;
                Output += t.Output;
            }
        };

        Value Texts(std::vector<std::wstring> const& texts)
        {
            auto list = Value::MakeArray();
            for (auto const& text : texts) list.Append(text);
            return list;
        }

        std::vector<std::wstring> Figures(Sum const& sum) { return { Chat::Grouped(sum.Input), Chat::Grouped(sum.Cached), Chat::Grouped(sum.Output) }; }
    }

    Value Tokens::ToJson() const
    {
        auto value = Value::MakeObject();
        value.Set(L"day", Day);
        value.Set(L"of", Of);
        value.Set(L"model", Model);
        value.Set(L"effort", Effort);
        value.Set(L"input", Input);
        value.Set(L"cached", Cached);
        value.Set(L"output", Output);
        return value;
    }

    Tokens Tokens::FromJson(Value const& value)
    {
        return { TextOf(value, L"day"), TextOf(value, L"of"), TextOf(value, L"model"), TextOf(value, L"effort"),
                 Number(value, L"input"), Number(value, L"cached"), Number(value, L"output") };
    }

    std::wstring ModelName(std::wstring_view model)
    {
        if (!model.starts_with(L"claude-")) return std::wstring(model);
        std::wstring name;
        bool number = false;
        for (auto rest = model.substr(7); !rest.empty();)
        {
            auto end = (std::min)(rest.find(L'-'), rest.size());
            auto part = rest.substr(0, end);
            rest = rest.substr((std::min)(end + 1, rest.size()));
            bool digits = !part.empty() && std::all_of(part.begin(), part.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; });
            // The day it was made says nothing to the user.
            if (part.empty() || (digits && part.size() >= 8)) continue;
            if (!name.empty()) name += digits && number ? L'.' : L' ';
            auto at = name.size();
            name += part;
            if (part[0] >= L'a' && part[0] <= L'z') name[at] = static_cast<wchar_t>(part[0] - L'a' + L'A');
            number = digits;
        }
        return name;
    }

    namespace
    {
        /// 0 and up to five more, at round figures that hold the most.
        std::vector<double> Marks(double most)
        {
            auto step = std::pow(10, std::floor(std::log10((std::max)(most, 1.0) / 4)));
            for (auto by : { 1.0, 2.0, 2.5, 5.0, 10.0 })
                if (step * by * 4 >= most)
                {
                    step *= by;
                    break;
                }
            step = (std::max)(step, 1.0);
            std::vector<double> marks{ 0 };
            while (marks.back() < most) marks.push_back(marks.back() + step);
            return marks;
        }

        /// A line for each model at each effort: all that was read and written
        /// since the period began, so a line never falls.
        Value Graph(TokenPage const& page, std::chrono::sys_days first, std::chrono::sys_days today, bool months, Chat::Say const& say, std::wstring const& language)
        {
            using namespace std::chrono;
            using Of = std::pair<std::wstring, std::wstring>;
            // By use in all time, so that a line keeps its colour in every period.
            std::map<Of, double> ever;
            for (auto const& each : page.All) ever[{ ModelName(each.Model), each.Effort }] += each.Input + each.Output;
            std::vector<std::pair<Of, double>> order(ever.begin(), ever.end());
            std::stable_sort(order.begin(), order.end(), [](auto const& a, auto const& b) { return a.second > b.second; });
            // There are eight colours that can be told apart.
            constexpr size_t Colours = 8;
            std::map<Of, size_t> lineOf;
            for (size_t i = 0; i < order.size(); ++i) lineOf[order[i].first] = order.size() > Colours ? (std::min)(i, Colours - 1) : i;

            std::map<size_t, double> total;
            std::map<Date, std::map<size_t, double>> byDay;
            double all = 0;
            for (auto const& each : page.All)
            {
                auto day = Read(each.Day);
                if (!day.ok() || sys_days(day) < first) continue;
                if (sys_days(day) > today) day = today;
                auto line = lineOf[{ ModelName(each.Model), each.Effort }];
                auto used = each.Input + each.Output;
                all += used;
                total[line] += used;
                byDay[months ? day.year() / day.month() / 1 : day][line] += used;
            }
            double most = 0;
            for (auto const& [line, used] : total) most = (std::max)(most, used);

            auto chart = Value::MakeObject();
            chart.Set(L"name", say(L"TokensAdded", { say(L"TokenUse", {}) }));
            chart.Set(L"total", Chat::TokensRounded(all, say));
            auto lines = Value::MakeArray();
            for (auto const& [line, used] : total)
            {
                auto const& [model, effort] = order[line].first;
                auto one = Value::MakeObject();
                one.Set(L"colour", static_cast<double>(line + 1));
                one.Set(L"name", order.size() > Colours && line == Colours - 1 ? say(L"PageOther", {}) : effort.empty() ? model : model + L" \x00B7 " + EffortName(effort, say));
                one.Set(L"text", Chat::Rounded(used));
                lines.Append(one);
            }
            chart.Set(L"lines", lines);

            auto marks = Marks(most);
            auto scale = Value::MakeArray();
            for (auto mark : marks) scale.Append(Chat::Rounded(mark));
            chart.Set(L"scale", scale);
            chart.Set(L"most", marks.back());

            auto points = Value::MakeArray();
            std::map<size_t, double> sofar;
            for (Date at = months ? Date(first).year() / Date(first).month() / 1 : Date(first); sys_days(at) <= today;
                 at = months ? Date(at + std::chrono::months(1)) : Date(sys_days(at) + days(1)))
            {
                auto point = Value::MakeObject();
                point.Set(L"label", Written(at, months, language));
                auto had = byDay.find(at);
                auto values = Value::MakeArray(), texts = Value::MakeArray();
                for (auto const& [line, whole] : total)
                {
                    if (had != byDay.end() && had->second.contains(line)) sofar[line] += had->second.at(line);
                    auto value = sofar[line];
                    values.Append(value);
                    texts.Append(Chat::Rounded(value));
                }
                point.Set(L"values", values);
                point.Set(L"texts", texts);
                points.Append(point);
            }
            chart.Set(L"points", points);
            return chart;
        }
    }

    Value TokenView(TokenPage const& page, double now, Chat::Say const& say, std::wstring const& language)
    {
        using namespace std::chrono;
        auto view = Value::MakeObject();
        auto choices = Value::MakeArray();
        for (auto [days, key] : { std::pair{ 7, L"TokensWeek" }, std::pair{ 30, L"TokensMonth" }, std::pair{ 0, L"TokensEver" } })
        {
            auto choice = Value::MakeObject();
            choice.Set(L"key", std::to_wstring(days));
            choice.Set(L"text", say(key, {}));
            choice.Set(L"on", days == page.Days);
            choices.Append(choice);
        }
        view.Set(L"choices", choices);
        view.Set(L"note", say(page.Counting ? L"TokensCounting" : L"TokensNote", {}));

        sys_days today = DayOf(now), first = page.Days ? today - days(page.Days - 1) : today;
        if (!page.Days)
            for (auto const& each : page.All)
                if (auto day = Read(each.Day); day.ok()) first = (std::min)(first, sys_days(day));
        // So many days are too thin to be seen.
        bool months = today - first > days(92);

        Sum sum;
        std::map<Date, Sum> byDay;
        std::map<std::pair<std::wstring, std::wstring>, Sum> byModel;
        std::map<std::wstring, Sum> byOf;
        for (auto const& each : page.All)
        {
            auto day = Read(each.Day);
            // A clock that has been wrong: what was tomorrow is today.
            if (!day.ok() || sys_days(day) < first) continue;
            if (sys_days(day) > today) day = today;
            sum.Add(each);
            byDay[months ? day.year() / day.month() / 1 : day].Add(each);
            byModel[{ ModelName(each.Model), each.Effort }].Add(each);
            byOf[each.Of].Add(each);
        }
        if (byModel.empty())
        {
            view.Set(L"nothing", say(L"TokensNothing", {}));
            return view;
        }

        auto charts = Value::MakeArray();
        if (page.Line) charts.Append(Graph(page, sys_days(first), today, months, say, language));
        else for (bool output : { true, false })
        {
            auto used = [&](Sum const& of) { return output ? of.Output : of.Input; };
            auto name = say(output ? L"TokensOutput" : L"TokensInput", {});
            auto bars = Value::MakeArray();
            double sofar = 0;
            for (Date at = months ? Date(first).year() / Date(first).month() / 1 : Date(first); sys_days(at) <= today;
                 at = months ? Date(at + std::chrono::months(1)) : Date(sys_days(at) + days(1)))
            {
                auto had = byDay.find(at);
                if (had != byDay.end()) sofar += used(had->second);
                auto bar = Value::MakeObject();
                bar.Set(L"label", Written(at, months, language));
                bar.Set(L"value", sofar);
                bar.Set(L"text", Chat::TokensText(sofar, say));
                bars.Append(bar);
            }
            auto chart = Value::MakeObject();
            chart.Set(L"name", say(L"TokensAdded", { name }));
            chart.Set(L"total", Chat::TokensRounded(used(sum), say));
            chart.Set(L"bars", bars);
            charts.Append(chart);
        }
        view.Set(L"charts", charts);

        auto tables = Value::MakeArray();
        auto add = [&](std::wstring const& name, std::vector<std::wstring> head, int words, auto const& sums, auto const& start)
        {
            for (auto key : { L"TokensInput", L"TokensCached", L"TokensOutput" }) head.push_back(say(key, {}));
            std::vector<std::pair<Sum, Value>> sorted;
            for (auto const& [of, its] : sums)
            {
                auto row = Value::MakeObject();
                std::vector<std::wstring> cells = start(of, row);
                for (auto& figure : Figures(its)) cells.push_back(std::move(figure));
                row.Set(L"cells", Texts(cells));
                sorted.emplace_back(its, row);
            }
            std::stable_sort(sorted.begin(), sorted.end(), [](auto const& a, auto const& b) { return a.first.Output > b.first.Output; });
            auto rows = Value::MakeArray();
            for (auto const& each : sorted) rows.Append(each.second);
            auto table = Value::MakeObject();
            table.Set(L"name", name);
            table.Set(L"words", words);
            table.Set(L"head", Texts(head));
            table.Set(L"rows", rows);
            if (sorted.size() > 1)
            {
                std::vector<std::wstring> all(static_cast<size_t>(words));
                all[0] = say(L"TokensSum", {});
                for (auto& figure : Figures(sum)) all.push_back(std::move(figure));
                table.Set(L"sum", Texts(all));
            }
            tables.Append(table);
        };
        add(say(L"TokensByModel", {}), { say(L"TokensModel", {}), say(L"EffortTitle", {}) }, 2, byModel,
            [&](auto const& of, Value&) { return std::vector{ of.first, EffortName(of.second, say) }; });
        if (!page.OfWhat.empty())
            add(page.OfWhat, { L"" }, 1, byOf, [&](std::wstring const& of, Value& row)
            {
                if (of != Deleted) row.Set(L"key", page.Link + of);
                auto name = page.Names.find(of);
                return std::vector{ name == page.Names.end() ? of : name->second };
            });
        view.Set(L"tables", tables);
        return view;
    }
}
