#include "pch.h"
#include "Usage/Plan.h"
#include "Times.h"
#include <algorithm>
#include <cmath>

namespace Agentur::Core::Usage
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        constexpr double NearlyAll = 80;

        double Number(Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(0) : 0;
        }

        /// The shortest first, and those for one model after the one for all.
        int Order(std::wstring const& kind)
        {
            return kind == L"five_hour" || kind == L"premium_interactions" ? 0 : kind == L"seven_day" || kind == L"chat" ? 1 : 2;
        }
    }

    bool Plan::Take(std::vector<Limit> const& limits, double at)
    {
        At = at;
        bool different = false;
        for (auto const& limit : limits)
        {
            auto had = std::find_if(Limits.begin(), Limits.end(), [&](auto const& each) { return each.Kind == limit.Kind; });
            if (had == Limits.end())
            {
                Limits.push_back(limit);
                different = true;
                continue;
            }
            different = different || std::lround(had->Percent) != std::lround(limit.Percent) || std::abs(had->Resets - limit.Resets) >= 60'000;
            *had = limit;
        }
        std::stable_sort(Limits.begin(), Limits.end(), [](auto const& a, auto const& b) { return Order(a.Kind) < Order(b.Kind); });
        return different;
    }

    Value Plan::ToJson() const
    {
        auto limits = Value::MakeArray();
        for (auto const& limit : Limits)
        {
            auto each = Value::MakeObject();
            each.Set(L"kind", limit.Kind);
            each.Set(L"percent", limit.Percent);
            each.Set(L"resets", limit.Resets);
            limits.Append(each);
        }
        auto value = Value::MakeObject();
        value.Set(L"at", At);
        value.Set(L"limits", limits);
        return value;
    }

    Plan Plan::FromJson(Value const& value)
    {
        Plan plan{ Number(value, L"at") };
        if (auto limits = value.Find(L"limits"))
            for (auto const& each : limits->Items()) plan.Limits.push_back({ TextOf(each, L"kind"), Number(each, L"percent"), Number(each, L"resets") });
        return plan;
    }

    PlanWords Tell(Plan const& plan, std::wstring const& agent, double now, Chat::Say const& say, std::wstring const& language)
    {
        PlanWords words;
        for (auto const& limit : plan.Limits)
        {
            // It has begun again since, and nothing has told of it yet.
            bool over = limit.Resets > 0 && limit.Resets <= now;
            auto percent = over ? 0 : static_cast<int>(std::lround(std::clamp(limit.Percent, 0.0, 100.0)));
            bool month = limit.Kind == L"premium_interactions" || limit.Kind == L"chat";
            if (words.Percent < 0)
            {
                words.Percent = percent;
                words.Label = month ? say(L"ShortMonth", {}) : limit.Kind == L"five_hour" ? say(L"ShortHours", { L"5" }) : say(L"ShortWeeks", { L"1" });
            }
            words.High = words.High || percent >= NearlyAll;

            auto name = say(limit.Kind == L"five_hour" ? L"PlanFiveHours" : limit.Kind == L"chat" ? L"PlanChat" : month ? L"PlanPremium" : L"PlanWeek", {});
            if (limit.Kind == L"seven_day_opus") name += L" (Opus)";
            else if (limit.Kind == L"seven_day_sonnet") name += L" (Sonnet)";
            words.Tip += L"\n" + name + L": " + std::to_wstring(percent) + L" %";
            if (!over && limit.Resets > 0) words.Tip += L" \x00B7 " + say(L"PlanResets", { Time::Ahead(limit.Resets, now, language) });
        }
        if (!words.Tip.empty()) words.Tip.insert(0, say(L"PlanOf", { agent }));
        return words;
    }
}
