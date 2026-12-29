#include "pch.h"
#include "Agents/Servers.h"

namespace Agentur::Core::Agents
{
    using Json::TextOf;
    using Json::Value;

    Value ToJson(std::vector<Server> const& servers)
    {
        auto list = Value::MakeArray();
        for (auto const& server : servers)
        {
            auto each = Value::MakeObject();
            each.Set(L"name", server.Name);
            each.Set(L"source", server.Source);
            each.Set(L"state", server.State);
            each.Set(L"tools", server.Tools);
            list.Append(each);
        }
        return list;
    }

    std::vector<Server> ServersFromJson(Value const* list)
    {
        std::vector<Server> servers;
        if (list)
            for (auto const& each : list->Items())
            {
                auto tools = each.Find(L"tools");
                servers.push_back({ TextOf(each, L"name"), TextOf(each, L"source"), TextOf(each, L"state"), tools ? static_cast<int>(tools->AsNumber().value_or(-1)) : -1 });
            }
        return servers;
    }
}
