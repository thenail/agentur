#include "pch.h"
#include "Chat/Form.h"
#include <algorithm>

namespace Agentur::Core::Chat
{
    using Json::TextOf;
    using Json::Value;
    using Kind = Form::Field::Kind;

    namespace
    {
        std::optional<double> NumberOf(Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber() : std::nullopt;
        }

        /// The ways there are to list what can be chosen: enum, with or
        /// without enumNames, and oneOf or anyOf with const and title.
        std::vector<Form::Field::Option> OptionsIn(Value const& schema)
        {
            std::vector<Form::Field::Option> options;
            for (auto name : { L"oneOf", L"anyOf" })
                if (auto list = schema.Find(name))
                    for (auto const& each : list->Items())
                        if (auto value = each.Find(L"const"); value && value->AsString())
                            options.push_back({ *value->AsString(), TextOf(each, L"title").empty() ? *value->AsString() : TextOf(each, L"title") });
            if (!options.empty()) return options;
            auto names = schema.Find(L"enumNames");
            if (auto list = schema.Find(L"enum"))
                for (size_t i = 0; i < list->Items().size(); ++i)
                    if (auto value = list->Items()[i].AsString())
                    {
                        auto label = names && i < names->Items().size() ? names->Items()[i].AsString().value_or(L"") : L"";
                        options.push_back({ *value, label.empty() ? *value : label });
                    }
            return options;
        }

        bool Within(Form::Field const& field, double amount)
        {
            return (!field.Least || amount >= *field.Least) && (!field.Most || amount <= *field.Most);
        }

        bool IsDigits(std::wstring_view text) { return !text.empty() && text.find_first_not_of(L"0123456789") == std::wstring_view::npos; }

        bool Fits(std::wstring const& format, std::wstring const& text)
        {
            if (format == L"email")
            {
                auto at = text.find(L'@');
                return at != std::wstring::npos && at > 0 && at + 1 < text.size() && text.find_first_of(L" \t\r\n") == std::wstring::npos;
            }
            if (format == L"uri")
            {
                auto colon = text.find(L':');
                return colon != std::wstring::npos && colon > 0 && colon + 1 < text.size() && text.find_first_of(L" \t\r\n") == std::wstring::npos;
            }
            if (format == L"date" || format == L"date-time")
            {
                std::wstring_view view(text);
                bool date = view.size() >= 10 && IsDigits(view.substr(0, 4)) && view[4] == L'-' && IsDigits(view.substr(5, 2)) && view[7] == L'-' && IsDigits(view.substr(8, 2));
                return date && (format == L"date" ? view.size() == 10 : view.size() > 10 && view[10] == L'T');
            }
            return true;
        }

        /// One value as the agent is to have it, or nothing when it will not
        /// do. Null: left empty.
        std::optional<Value> Checked(Form::Field const& field, Value const& given)
        {
            auto isOption = [&](std::wstring const& value)
            {
                return std::any_of(field.Options.begin(), field.Options.end(), [&](auto const& option) { return option.Value == value; });
            };
            switch (field.Is)
            {
            case Kind::YesNo:
                if (!given.AsBool()) return std::nullopt;
                return given;
            case Kind::Number:
            case Kind::Integer:
            {
                auto number = given.AsNumber();
                if (!number || !std::isfinite(*number) || !Within(field, *number)) return std::nullopt;
                if (field.Is == Kind::Integer && *number != std::floor(*number)) return std::nullopt;
                return given;
            }
            case Kind::Choices:
            {
                if (given.GetKind() != Value::Kind::Array) return std::nullopt;
                if (given.Items().empty() && !field.Required) return Value{};
                for (auto const& each : given.Items())
                    if (!each.AsString() || !isOption(*each.AsString())) return std::nullopt;
                if (!Within(field, static_cast<double>(given.Items().size()))) return std::nullopt;
                return given;
            }
            default:
            {
                auto text = given.AsString();
                if (!text) return std::nullopt;
                if (text->empty()) return Value{};
                if (field.Is == Kind::Choice) return isOption(*text) || field.Other ? std::optional(given) : std::nullopt;
                if (!Within(field, static_cast<double>(text->size())) || !Fits(field.Format, *text)) return std::nullopt;
                return given;
            }
            }
        }
    }

    Form Form::Read(Value const& request)
    {
        Form form;
        auto schema = request.Find(L"requested_schema");
        if (!schema) return form;
        auto properties = schema->Find(L"properties");
        auto required = schema->Find(L"required");
        if (!properties) return form;
        for (auto const& [name, each] : properties->Members())
        {
            Field field;
            field.Name = name;
            field.Title = TextOf(each, L"title");
            if (field.Title.empty()) field.Title = Humanize(name);
            field.Description = TextOf(each, L"description");
            if (auto value = each.Find(L"default")) field.Default = *value;
            if (required)
                field.Required = std::any_of(required->Items().begin(), required->Items().end(), [&](auto const& r) { return r.AsString() == name; });
            auto type = TextOf(each, L"type");
            field.Options = OptionsIn(each);
            if (type == L"boolean") field.Is = Kind::YesNo;
            else if (type == L"number" || type == L"integer")
            {
                field.Is = type == L"number" ? Kind::Number : Kind::Integer;
                field.Least = NumberOf(each, L"minimum");
                field.Most = NumberOf(each, L"maximum");
            }
            else if (type == L"array")
            {
                field.Is = Kind::Choices;
                if (auto items = each.Find(L"items")) field.Options = OptionsIn(*items);
                field.Least = NumberOf(each, L"minItems");
                field.Most = NumberOf(each, L"maxItems");
                if (field.Options.empty()) form.Unknown = true;
            }
            else if (!field.Options.empty())
            {
                field.Is = Kind::Choice;
                field.Other = Json::IsSet(request, L"own");
            }
            else if (type == L"string" && !each.Find(L"enum") && !each.Find(L"oneOf") && !each.Find(L"anyOf"))
            {
                field.Format = TextOf(each, L"format");
                field.Least = NumberOf(each, L"minLength");
                field.Most = NumberOf(each, L"maxLength");
            }
            else form.Unknown = true;
            form.Fields.push_back(std::move(field));
        }
        return form;
    }

    std::optional<Value> Form::Take(Value const& answer) const
    {
        if (Unknown) return std::nullopt;
        auto given = answer.Find(L"content");
        if (!given || given->GetKind() != Value::Kind::Object) return std::nullopt;
        auto content = Value::MakeObject();
        for (auto const& field : Fields)
        {
            auto value = given->Find(field.Name);
            if (value && !value->IsNull())
            {
                auto checked = Checked(field, *value);
                if (!checked) return std::nullopt;
                if (!checked->IsNull())
                {
                    content.Set(field.Name, *checked);
                    continue;
                }
            }
            if (field.Required) return std::nullopt;
        }
        return content;
    }

    Value Form::ToView() const
    {
        constexpr wchar_t const* kinds[]{ L"text", L"number", L"integer", L"yes", L"choice", L"choices" };
        auto fields = Value::MakeArray();
        for (auto const& each : Fields)
        {
            auto field = Value::MakeObject();
            field.Set(L"name", each.Name);
            field.Set(L"title", Visible(each.Title));
            field.Set(L"is", kinds[static_cast<int>(each.Is)]);
            if (!each.Description.empty()) field.Set(L"description", Visible(each.Description));
            if (!each.Format.empty()) field.Set(L"format", each.Format);
            if (each.Required) field.Set(L"required", true);
            if (each.Other) field.Set(L"other", true);
            if (each.Least) field.Set(L"least", *each.Least);
            if (each.Most) field.Set(L"most", *each.Most);
            // One that would not do is not begun with.
            if (!each.Default.IsNull() && Checked(each, each.Default)) field.Set(L"default", each.Default);
            if (!each.Options.empty())
            {
                auto options = Value::MakeArray();
                for (auto const& option : each.Options)
                {
                    auto one = Value::MakeObject();
                    one.Set(L"value", option.Value);
                    one.Set(L"label", Visible(option.Label));
                    options.Append(one);
                }
                field.Set(L"options", options);
            }
            fields.Append(field);
        }
        return fields;
    }

    Value Form::Tell(Value const& content, Say const& say) const
    {
        auto told = Value::MakeArray();
        for (auto const& field : Fields)
        {
            auto value = content.Find(field.Name);
            if (!value) continue;
            auto label = [&](std::wstring const& text)
            {
                for (auto const& option : field.Options)
                    if (option.Value == text) return option.Label;
                return text;
            };
            std::wstring text;
            if (auto yes = value->AsBool()) text = say(*yes ? L"Yes" : L"No", {});
            else if (auto number = value->AsNumber())
            {
                wchar_t digits[64];
                swprintf_s(digits, L"%.10g", *number);
                text = digits;
            }
            else if (auto words = value->AsString()) text = label(*words);
            for (auto const& each : value->Items()) text += (text.empty() ? L"" : L", ") + label(each.AsString().value_or(L""));
            auto row = Value::MakeObject();
            row.Set(L"name", Visible(field.Title));
            row.Set(L"text", Visible(text));
            told.Append(row);
        }
        return told;
    }
}
