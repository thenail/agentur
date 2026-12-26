#include "pch.h"
#include "Chat/Item.h"

namespace Agentur::Core::Chat
{
    Json::Value Item::ToJson() const
    {
        auto value = Json::Value::MakeObject();
        value.Set(L"id", Id);
        if (!Parent.empty()) value.Set(L"parent", Parent);
        value.Set(L"kind", static_cast<int>(Kind));
        value.Set(L"state", static_cast<int>(State));
        if (!Name.empty()) value.Set(L"name", Name);
        if (!Text.empty()) value.Set(L"text", Text);
        if (!Input.IsNull()) value.Set(L"input", Input);
        if (!Output.IsNull()) value.Set(L"output", Output);
        if (!Details.IsNull()) value.Set(L"details", Details);
        if (!Images.empty())
        {
            auto images = Json::Value::MakeArray();
            for (auto const& image : Images) images.Append(image);
            value.Set(L"images", images);
        }
        if (Started) value.Set(L"started", Started);
        if (Ended) value.Set(L"ended", Ended);
        if (Removed) value.Set(L"removed", true);
        return value;
    }

    Item Item::FromJson(Json::Value const& value)
    {
        auto number = [&](wchar_t const* name)
        {
            auto found = value.Find(name);
            return found ? found->AsNumber().value_or(0) : 0;
        };
        auto part = [&](wchar_t const* name)
        {
            auto found = value.Find(name);
            return found ? *found : Json::Value{};
        };

        Item item;
        item.Id = Json::TextOf(value, L"id");
        item.Parent = Json::TextOf(value, L"parent");
        int kind = static_cast<int>(number(L"kind")), state = static_cast<int>(number(L"state"));
        if (kind >= 0 && kind <= static_cast<int>(Chat::Kind::Notice)) item.Kind = static_cast<Chat::Kind>(kind);
        if (state >= 0 && state <= static_cast<int>(Chat::State::Withdrawn)) item.State = static_cast<Chat::State>(state);
        item.Name = Json::TextOf(value, L"name");
        item.Text = Json::TextOf(value, L"text");
        item.Input = part(L"input");
        item.Output = part(L"output");
        item.Details = part(L"details");
        if (auto images = value.Find(L"images"))
            for (auto const& image : images->Items()) item.Images.push_back(image.AsString().value_or(L""));
        item.Started = number(L"started");
        item.Ended = number(L"ended");
        item.Removed = Json::IsSet(value, L"removed");
        return item;
    }
}
