#include "pch.h"
#include "Agents/Acp/OpenCode.h"
#include "Others/Others.h"
#include <algorithm>

namespace Agentur::Core::Agents::Acp::OpenCode
{
    using Json::TextOf;
    using Json::Value;

    Launch Start(std::wstring const& mode)
    {
        auto rule = mode == L"bypassPermissions" ? L"allow" : L"ask";
        auto permission = Value::MakeObject();
        permission.Set(L"edit", rule);
        permission.Set(L"bash", rule);
        // Its tools of a server are named server_tool. A server runs whatever it is given, so adding one is asked about as a command is.
        permission.Set(std::wstring(Others::ServerName) + L"_" + Others::AskedTool, rule);
        auto settings = Value::MakeObject();
        settings.Set(L"permission", permission);
        settings.Set(L"autoupdate", false);
        return { { L"acp" }, { { SettingsVariable, Json::WriteCompact(settings) }, { L"OPENCODE_DISABLE_AUTOUPDATE", L"1" } } };
    }

    void WithServers(std::wstring const& settings, Launch& launch)
    {
        auto given = Json::Parse(settings);
        auto servers = given ? given->Find(L"mcpServers") : nullptr;
        if (!servers) return;
        auto own = std::find_if(launch.Environment.begin(), launch.Environment.end(), [](auto const& each) { return each.first == SettingsVariable; });
        if (own == launch.Environment.end()) own = launch.Environment.insert(launch.Environment.end(), { SettingsVariable, L"{}" });
        auto whole = Json::Parse(own->second).value_or(Value::MakeObject());
        auto mcp = whole.Find(L"mcp") ? *whole.Find(L"mcp") : Value::MakeObject();
        for (auto const& [name, server] : servers->Members())
        {
            auto command = Value::MakeArray();
            command.Append(TextOf(server, L"command"));
            if (auto arguments = server.Find(L"args"))
                for (auto const& each : arguments->Items()) command.Append(each);
            auto entry = Value::MakeObject();
            entry.Set(L"type", L"local");
            entry.Set(L"command", command);
            entry.Set(L"enabled", true);
            if (auto environment = server.Find(L"env")) entry.Set(L"environment", *environment);
            mcp.Set(name, entry);
        }
        whole.Set(L"mcp", mcp);
        own->second = Json::WriteCompact(whole);
    }

    namespace
    {
        double Number(Value const* holder, wchar_t const* name)
        {
            auto value = holder ? holder->Find(name) : nullptr;
            return value ? value->AsNumber().value_or(0) : 0;
        }
    }

    std::vector<std::wstring> RepliesArguments(std::wstring const& session) { return { L"session", L"export", session }; }

    std::vector<Usage::Reply> RepliesIn(std::string_view answer)
    {
        std::vector<Usage::Reply> replies;
        auto whole = Json::Parse(Json::FromUtf8(answer));
        auto messages = whole ? whole->Find(L"messages") : nullptr;
        if (!messages) return replies;
        for (auto const& each : messages->Items())
        {
            auto tokens = each.Find(L"tokens");
            if (TextOf(each, L"type") != L"assistant" || !tokens) continue;
            auto model = each.Find(L"model");
            auto time = each.Find(L"time");
            auto cache = tokens->Find(L"cache");
            Usage::Reply reply;
            reply.Id = TextOf(each, L"id");
            reply.Time = Number(time, L"created");
            if (model) reply.Model = TextOf(*model, L"providerID") + L"/" + TextOf(*model, L"id");
            // "default" is what it has when none was chosen.
            if (auto variant = model ? TextOf(*model, L"variant") : L""; variant != L"default") reply.Effort = variant;
            reply.Fresh = Number(tokens, L"input");
            reply.Kept = Number(cache, L"write");
            reply.Cached = Number(cache, L"read");
            // As Claude's, the thinking is written too.
            reply.Output = Number(tokens, L"output") + Number(tokens, L"reasoning");
            // One that is being written, or failed before anything came.
            if (reply.Id.empty() || reply.Fresh + reply.Kept + reply.Cached + reply.Output == 0) continue;
            replies.push_back(std::move(reply));
        }
        return replies;
    }

    std::vector<std::wstring> PlanArguments() { return { L"api", L"GET", L"/api/experimental/usage/limits" }; }

    std::vector<std::string> PlanQuestion() { return {}; }

    std::optional<std::vector<Usage::Limit>> PlanAnswer(std::string& heard)
    {
        auto end = heard.find_last_not_of(" \t\r\n");
        auto whole = Json::Parse(Json::FromUtf8(std::string_view(heard).substr(0, end == std::string::npos ? 0 : end + 1)));
        // A null data is not found, so the place it was asked for says it is whole.
        if (!whole || whole->GetKind() != Value::Kind::Object || (!whole->Find(L"data") && !whole->Find(L"location"))) return std::nullopt;
        heard.clear();
        std::vector<Usage::Limit> limits;
        auto data = whole->Find(L"data");
        if (!data || data->GetKind() != Value::Kind::Object) return limits;
        if (auto go = data->Find(L"go"); go && go->GetKind() == Value::Kind::Object)
            for (auto [name, kind] : { std::pair{ L"rolling", L"five_hour" }, std::pair{ L"weekly", L"seven_day" }, std::pair{ L"monthly", L"month" } })
                if (auto meter = go->Find(name)) limits.push_back({ kind, Number(meter, L"percent"), Number(meter, L"resetsAt") });
        if (auto budgets = data->Find(L"budgets"))
            for (auto const& each : budgets->Items())
            {
                auto most = Number(&each, L"limit");
                if (most <= 0) continue;
                std::wstring models;
                if (auto some = each.Find(L"models"); some && TextOf(each, L"coverage") == L"models")
                    for (auto const& model : some->Items()) models += (models.empty() ? L"" : L", ") + TextOf(model, L"name");
                limits.push_back({ L"budget:" + TextOf(each, L"id"), 100 * Number(&each, L"spent") / most, Number(&each, L"resetsAt"), models });
            }
        return limits;
    }
}
