#include "pch.h"
#include "Chat/Context.h"
#include "Times.h"
#include <algorithm>
#include <cmath>

namespace Agentur::Core::Chat
{
    using Json::Value;

    namespace
    {
        /// Below this, making the service read it all again is not worth a
        /// word.
        constexpr double Long = 50'000;
        constexpr double Minute = 60'000;

        double Number(Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(0) : 0;
        }
    }

    void Context::Take(Value const& usage, double at)
    {
        // A reply can take several requests; the last one is what counts.
        auto all = usage.Find(L"iterations");
        auto const& last = all && !all->Items().empty() ? all->Items().back() : usage;
        auto used = Number(last, L"input_tokens") + Number(last, L"cache_creation_input_tokens") +
                    Number(last, L"cache_read_input_tokens") + Number(last, L"output_tokens");
        if (used <= 0) return;
        Used = used;
        At = at;
        auto written = last.Find(L"cache_creation");
        if (!written) written = usage.Find(L"cache_creation");
        if (!written) return;
        if (Number(*written, L"ephemeral_1h_input_tokens") > 0) Lifetime = 60;
        else if (Number(*written, L"ephemeral_5m_input_tokens") > 0) Lifetime = 5;
    }

    Value Context::ToJson() const
    {
        auto value = Value::MakeObject();
        value.Set(L"used", Used);
        value.Set(L"room", Room);
        value.Set(L"at", At);
        value.Set(L"lifetime", Lifetime);
        value.Set(L"model", Model);
        value.Set(L"byUse", ByUse);
        return value;
    }

    Context Context::FromJson(Value const& value)
    {
        Context context;
        context.Used = Number(value, L"used");
        context.Room = Number(value, L"room");
        context.At = Number(value, L"at");
        context.Lifetime = static_cast<int>(Number(value, L"lifetime"));
        context.Model = Json::TextOf(value, L"model");
        context.ByUse = Json::IsSet(value, L"byUse");
        return context;
    }

    double RoomOf(std::map<std::wstring, double> const& rooms, std::wstring const& model)
    {
        double found = 0;
        for (auto const& [name, room] : rooms)
            // "claude-x[1m]" is claude-x, asked for with more room.
            if (!model.empty() && (name == model || name.starts_with(model + L"["))) found = room;
        return found;
    }

    ContextWords Tell(Context const& context, double now, Say const& say)
    {
        ContextWords words;
        if (context.Room > 0)
        {
            words.Percent = 0;
            if (context.Used > 0)
            {
                words.Percent = static_cast<int>((std::clamp)(std::round(context.Used * 100 / context.Room), 1.0, 100.0));
                words.Amount = say(L"ContextAmount", { Grouped(context.Used), Grouped(context.Room) });
            }
        }
        if (!context.Lifetime || !context.At || context.Used <= 0) return words;

        auto life = context.Lifetime * Minute;
        auto left = context.At + life - now;
        words.Until = left > 0 ? Time::Clock(context.At + life) : say(L"CacheExpired", {});
        if (left > 0) words.Left = say(L"ShortMinutes", { std::to_wstring(static_cast<int>(std::ceil(left / Minute))) });
        words.Warm = left > 0 && context.Used >= Long;
        return words;
    }
}
