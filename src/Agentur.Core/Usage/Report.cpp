#include "pch.h"
#include "Usage/Report.h"

namespace Agentur::Core::Usage
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        Value Write(std::vector<Spent> const& parts)
        {
            auto list = Value::MakeArray();
            for (auto const& part : parts)
            {
                auto each = Value::MakeObject();
                each.Set(L"name", part.Name);
                each.Set(L"more", part.More);
                each.Set(L"percent", part.Percent);
                list.Append(each);
            }
            return list;
        }

        std::vector<Spent> Read(Value const* list)
        {
            std::vector<Spent> parts;
            if (list)
                for (auto const& each : list->Items())
                {
                    auto percent = each.Find(L"percent");
                    parts.push_back({ TextOf(each, L"name"), TextOf(each, L"more"), percent ? static_cast<int>(percent->AsNumber().value_or(0)) : 0 });
                }
            return parts;
        }

        Value Write(Period const& period)
        {
            auto value = Value::MakeObject();
            value.Set(L"habits", Write(period.Habits));
            value.Set(L"extras", Write(period.Extras));
            value.Set(L"fix", period.Fix);
            return value;
        }

        Period ReadPeriod(Value const* value)
        {
            if (!value) return {};
            return { Read(value->Find(L"habits")), Read(value->Find(L"extras")), TextOf(*value, L"fix") };
        }
    }

    Value Report::ToJson() const
    {
        auto value = Value::MakeObject();
        value.Set(L"email", Email);
        value.Set(L"organization", Organization);
        value.Set(L"plan", Plan);
        value.Set(L"told", Told);
        value.Set(L"day", Write(Day));
        value.Set(L"week", Write(Week));
        return value;
    }

    Report Report::FromJson(Value const& value)
    {
        return { TextOf(value, L"email"), TextOf(value, L"organization"), TextOf(value, L"plan"), Json::IsSet(value, L"told"), ReadPeriod(value.Find(L"day")), ReadPeriod(value.Find(L"week")) };
    }
}
