#include "pch.h"
#include "Chat/Permissions.h"
#include "Times.h"

namespace Agentur::Core::Chat
{
    namespace
    {
        using Json::TextOf;
        using Json::Value;

        Item CardOf(Answered const& answered)
        {
            Item item;
            item.Kind = Kind::Request;
            item.State = State::Open;
            item.Name = answered.Tool;
            item.Input = answered.Input;
            return item;
        }

        wchar_t const* KeyOf(std::wstring_view answer)
        {
            if (answer == L"allow" || answer == L"approve" || answer == L"edits") return L"LogAllowed";
            if (answer == L"always") return L"LogAlways";
            if (answer == L"deny" || answer == L"keep") return L"LogDenied";
            return L"AnsweredElsewhere";
        }
    }

    Value Answered::ToJson() const
    {
        auto value = Value::MakeObject();
        value.Set(L"number", static_cast<double>(Number));
        value.Set(L"conversation", Conversation);
        value.Set(L"time", Time);
        value.Set(L"tool", Tool);
        value.Set(L"input", Input);
        value.Set(L"answer", Answer);
        return value;
    }

    Answered Answered::FromJson(Value const& value)
    {
        auto number = [&](wchar_t const* name) { auto found = value.Find(name); return found ? found->AsNumber().value_or(0) : 0; };
        Answered answered;
        answered.Number = static_cast<long long>(number(L"number"));
        answered.Conversation = TextOf(value, L"conversation");
        answered.Time = number(L"time");
        answered.Tool = TextOf(value, L"tool");
        if (auto input = value.Find(L"input")) answered.Input = *input;
        answered.Answer = TextOf(value, L"answer");
        return answered;
    }

    bool IsPermission(std::wstring_view tool) { return tool != L"AskUserQuestion" && tool != L"elicitation"; }

    Value PermissionGroups(std::vector<Answered> const& answers, std::function<Setting(std::wstring const& conversation)> const& settingOf, double now, std::wstring const& language)
    {
        auto groups = Value::MakeArray();
        std::wstring day;
        auto group = Value::MakeObject(), rows = Value::MakeArray();
        auto close = [&]
        {
            if (rows.Items().empty()) return;
            group.Set(L"name", day);
            group.Set(L"rows", rows);
            groups.Append(group);
            rows = Value::MakeArray();
        };
        for (auto const& each : answers)
        {
            if (!IsPermission(each.Tool)) continue;
            auto setting = settingOf(each.Conversation);
            auto its = Time::Day(each.Time, now, setting.Say, language);
            if (its != day)
            {
                close();
                day = its;
            }
            auto view = Describe(CardOf(each), setting);
            auto what = TextOf(view, L"what");
            auto row = Value::MakeObject();
            row.Set(L"key", std::to_wstring(each.Number));
            row.Set(L"title", what.empty() ? TextOf(view, L"title") : what);
            row.Set(L"end", setting.Say(KeyOf(each.Answer), {}) + L" \x00B7 " + Time::Clock(each.Time));
            rows.Append(row);
        }
        close();
        return groups;
    }

    Value PermissionBlocks(Answered const& answered, Setting const& setting)
    {
        auto view = Describe(CardOf(answered), setting);
        auto body = view.Find(L"body");
        return body ? *body : Value::MakeArray();
    }
}
