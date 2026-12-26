#include "pch.h"
#include "Chat/Shorten.h"
#include "Chat/Describe.h"
#include "Chat/Words.h"

namespace Agentur::Core::Chat
{
    namespace
    {
        using Json::Value;

        size_t SizeOf(Value const& value)
        {
            size_t size = 0;
            if (value.GetKind() == Value::Kind::String) size = value.AsString()->size();
            for (auto const& each : value.Items()) size += SizeOf(each) + 1;
            for (auto const& [name, each] : value.Members()) size += SizeOf(each) + 1;
            return size;
        }

        /// The first so many characters, and never half of one.
        std::wstring First(std::wstring const& text, size_t count)
        {
            if (text.size() <= count) return text;
            if (count && IS_HIGH_SURROGATE(text[count - 1])) --count;
            return text.substr(0, count);
        }

        std::wstring CutText(std::wstring const& text, size_t& room, double& missing)
        {
            if (text.size() <= room)
            {
                room -= text.size();
                return text;
            }
            // Half of some data is not data any more, but signs that nobody
            // should have to read.
            auto kept = IsData(text) ? std::wstring() : First(text, room);
            missing += static_cast<double>(Json::ToUtf8(std::wstring_view(text).substr(kept.size())).size());
            room = 0;
            return kept;
        }

        Value Cut(Value const& value, size_t& room, double& missing)
        {
            switch (value.GetKind())
            {
            case Value::Kind::String: return CutText(*value.AsString(), room, missing);
            case Value::Kind::Array:
            {
                auto cut = Value::MakeArray();
                for (auto const& each : value.Items())
                    if (room) cut.Append(Cut(each, room, missing));
                    else missing += static_cast<double>(SizeOf(each));
                return cut;
            }
            case Value::Kind::Object:
            {
                auto cut = Value::MakeObject();
                for (auto const& [name, each] : value.Members()) cut.Set(name, Cut(each, room, missing));
                return cut;
            }
            default: return value;
            }
        }
    }

    bool IsTooLong(Item const& item)
    {
        if (item.Kind != Kind::Task && (item.Kind != Kind::Activity || !ChangedFile(item).empty())) return false;
        return item.Text.size() > MostOutput || item.Text.size() + SizeOf(item.Output) > MostOutput;
    }

    Item Shortened(Item item)
    {
        size_t room = MostOutput;
        double missing = 0;
        item.Text = CutText(item.Text, room, missing);
        item.Output = Cut(item.Output, room, missing);
        if (!missing) return item;
        if (item.Details.GetKind() != Value::Kind::Object) item.Details = Value::MakeObject();
        if (auto before = item.Details.Find(L"cut")) missing += before->AsNumber().value_or(0);
        item.Details.Set(L"cut", missing);
        return item;
    }

    Value Brief(Value const& value)
    {
        constexpr size_t MostText = 400, MostItems = 20;
        if (value.GetKind() == Value::Kind::String) return First(*value.AsString(), MostText);
        if (value.GetKind() == Value::Kind::Array)
        {
            auto brief = Value::MakeArray();
            for (size_t i = 0; i < value.Items().size() && i < MostItems; ++i) brief.Append(Brief(value.Items()[i]));
            return brief;
        }
        if (value.GetKind() != Value::Kind::Object) return value;
        auto brief = Value::MakeObject();
        for (auto const& [name, each] : value.Members()) brief.Set(name, Brief(each));
        return brief;
    }
}
