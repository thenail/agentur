#include "pch.h"
#include "Agents/Session.h"
#include "Times.h"
#include <algorithm>

namespace Agentur::Core::Agents
{
    using Chat::Item;
    using Chat::Kind;
    using Chat::State;
    using Json::Value;

    Session::Session(Sender send, std::function<double()> now) : m_send(std::move(send))
    {
        if (!now) now = Time::Now;
        m_now = [this, now = std::move(now)] { return m_replayed ? m_replayed : now(); };
    }

    void Session::Load(std::wstring id, std::wstring run, std::vector<Item> items)
    {
        m_id = std::move(id);
        m_run = std::move(run);
        for (auto& item : items) Add(std::move(item));
        m_changed.clear();
    }

    Chat::Context Session::Context() const
    {
        auto context = m_context;
        context.Room = Chat::RoomOf(m_rooms, m_context.Model);
        return context;
    }

    Item const* Session::Doing() const
    {
        if (!m_working) return nullptr;
        for (auto item = m_items.rbegin(); item != m_items.rend(); ++item)
            if (item->State == State::Running && !item->Removed && (item->Kind == Kind::Activity || item->Kind == Kind::Thinking))
                return &*item;
        return nullptr;
    }

    void Cut(std::wstring& text)
    {
        if (text.size() <= MostOutput) return;
        auto missing = (text.size() - MostOutput + 1023) / 1024;
        text.resize(MostOutput);
        text += L"\n\x2026 +" + std::to_wstring(missing) + L" KB";
    }

    Item* Session::Find(std::wstring_view id)
    {
        auto found = m_index.find(id);
        return found == m_index.end() ? nullptr : &m_items[found->second];
    }

    void Session::Touch(std::wstring const& id)
    {
        if (std::find(m_changed.begin(), m_changed.end(), id) == m_changed.end()) m_changed.push_back(id);
    }

    Item& Session::Add(Item item)
    {
        if (!item.Started) item.Started = m_now();
        Touch(item.Id);
        if (auto existing = Find(item.Id))
        {
            *existing = std::move(item);
            return *existing;
        }
        m_index[item.Id] = m_items.size();
        m_items.push_back(std::move(item));
        return m_items.back();
    }

    void Session::KeepTodo(Value list, std::wstring const& by)
    {
        std::wstring shown;
        for (auto item = m_items.rbegin(); item != m_items.rend() && shown.empty(); ++item)
        {
            if (item->Kind == Kind::User && item->Parent.empty() && !item->Removed) break;
            if (item->Kind == Kind::Todo && item->Id != Chat::TodoNow) shown = item->Id;
        }
        // The same each time it is read from the agent's file.
        if (shown.empty() && !list.Items().empty()) shown = by.empty() ? NewId(L"todo:") : L"todo:" + by;
        for (auto const& id : { std::wstring(Chat::TodoNow), shown })
        {
            if (id.empty()) continue;
            Item item;
            item.Id = id;
            item.Kind = Kind::Todo;
            item.Input = list;
            if (auto known = Find(id)) item.Started = known->Started;
            Add(std::move(item));
        }
    }

    void Session::AddSaid(Message const& message)
    {
        Item item;
        item.Id = NewId(L"u");
        item.Kind = Kind::User;
        item.Text = message.Text;
        std::vector<Attached> files;
        for (auto const& file : message.Files)
            if (file.Data.empty()) files.push_back(file);
            else item.Images.push_back(L"data:" + file.Media + L";base64," + file.Data);
        if (!files.empty())
        {
            item.Details = Value::MakeObject();
            item.Details.Set(L"files", Message::ToJson(files));
        }
        Add(std::move(item));
    }

    void Session::Finish(Item& item, State state)
    {
        item.State = state;
        item.Ended = m_now();
        Touch(item.Id);
    }

    std::wstring Session::NewId(wchar_t const* prefix) { return prefix + m_run + std::to_wstring(++m_numbered); }

    Item& Session::Notice(std::wstring name, std::wstring text, Value input, State state)
    {
        Item item;
        item.Id = NewId(L"n");
        item.Kind = Kind::Notice;
        item.State = state;
        item.Name = std::move(name);
        item.Text = std::move(text);
        item.Input = std::move(input);
        m_saidSomething = true;
        return Add(std::move(item));
    }

    void Session::Tell(std::wstring name, Value input)
    {
        // Not something the turn has said: that is still to come.
        bool said = m_saidSomething;
        Notice(std::move(name), {}, std::move(input));
        m_saidSomething = said;
    }

    void Session::Chose(Value input)
    {
        if (!m_items.empty() && m_items.back().Kind == Kind::Notice && m_items.back().Name == L"chosen")
        {
            m_items.back().Input = std::move(input);
            Touch(m_items.back().Id);
        }
        else Tell(L"chosen", std::move(input));
    }

    void Session::Other(std::wstring const& type, Value const& message)
    {
        auto contents = Value::MakeObject();
        contents.Set(L"type", Chat::Humanize(type));
        for (auto const& [name, value] : message.Members())
            if (name != L"type" && name != L"subtype" && name != L"uuid" && name != L"session_id" && name != L"sessionUpdate" && name != L"_meta")
                contents.Set(name, value);
        Tell(L"other", contents);
    }

    std::vector<Item> Session::TakeChanged()
    {
        std::vector<Item> changed;
        for (auto const& id : m_changed)
            if (auto item = Find(id)) changed.push_back(*item);
        m_changed.clear();
        return changed;
    }

    bool Session::HasTasks() const
    {
        return std::any_of(m_items.begin(), m_items.end(),
                           [](Item const& i) { return i.Kind == Kind::Task && i.State == State::Running; });
    }
}
