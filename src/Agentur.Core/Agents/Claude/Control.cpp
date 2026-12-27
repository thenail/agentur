#include "pch.h"
#include <algorithm>
#include <cwctype>
#include "Agents/Claude/Control.h"
#include "Times.h"

namespace Agentur::Core::Agents::Claude::Control
{
    using Json::TextOf;

    namespace
    {
        std::string Line(Json::Value const& message) { return Json::ToUtf8(Json::WriteCompact(message)); }
    }

    std::vector<std::wstring> Arguments(std::wstring_view permissionMode, std::wstring_view model, std::wstring_view resume,
                                        std::wstring_view effort, bool fork)
    {
        std::vector<std::wstring> arguments{ L"-p", L"--input-format", L"stream-json", L"--output-format", L"stream-json", L"--verbose",
                 L"--include-partial-messages", L"--permission-prompt-tool", L"stdio",
                 // Only makes it possible to choose later: nothing is allowed by this.
                 L"--allow-dangerously-skip-permissions",
                 L"--permission-mode", permissionMode.empty() ? L"manual" : std::wstring(permissionMode) };
        for (auto [name, value] : { std::pair{ L"--model", model }, std::pair{ L"--effort", effort }, std::pair{ L"--resume", resume } })
            if (!value.empty())
            {
                arguments.push_back(name);
                arguments.emplace_back(value);
            }
        if (fork && !resume.empty()) arguments.push_back(L"--fork-session");
        return arguments;
    }

    std::string Request(std::wstring_view requestId, Json::Value request)
    {
        auto message = Json::Value::MakeObject();
        message.Set(L"type", L"control_request");
        message.Set(L"request_id", std::wstring(requestId));
        message.Set(L"request", std::move(request));
        return Line(message);
    }

    Json::Value SetEffort(std::wstring_view level)
    {
        auto settings = Json::Value::MakeObject();
        settings.Set(L"effortLevel", level.empty() ? Json::Value{} : Json::Value(std::wstring(level)));
        auto request = Json::Value::MakeObject();
        request.Set(L"subtype", L"apply_flag_settings");
        request.Set(L"settings", std::move(settings));
        return request;
    }

    std::wstring EffortIn(Json::Value const& settings)
    {
        auto applied = settings.Find(L"applied");
        return applied ? TextOf(*applied, L"effort") : L"";
    }

    std::string Reply(std::wstring_view requestId, Json::Value response)
    {
        auto outer = Json::Value::MakeObject();
        outer.Set(L"subtype", L"success");
        outer.Set(L"request_id", std::wstring(requestId));
        outer.Set(L"response", std::move(response));
        auto message = Json::Value::MakeObject();
        message.Set(L"type", L"control_response");
        message.Set(L"response", std::move(outer));
        return Line(message);
    }

    std::string ReplyError(std::wstring_view requestId, std::wstring_view error)
    {
        auto outer = Json::Value::MakeObject();
        outer.Set(L"subtype", L"error");
        outer.Set(L"request_id", std::wstring(requestId));
        outer.Set(L"error", std::wstring(error));
        auto message = Json::Value::MakeObject();
        message.Set(L"type", L"control_response");
        message.Set(L"response", std::move(outer));
        return Line(message);
    }

    std::string UserMessage(Message const& said, std::wstring const& id)
    {
        auto inner = Json::Value::MakeObject();
        inner.Set(L"role", L"user");
        auto text = WithFiles(said);
        auto parts = Json::Value::MakeArray();
        for (auto const& file : said.Files)
        {
            if (file.Data.empty()) continue;
            auto source = Json::Value::MakeObject();
            source.Set(L"type", L"base64");
            source.Set(L"media_type", file.Media);
            source.Set(L"data", file.Data);
            auto part = Json::Value::MakeObject();
            part.Set(L"type", L"image");
            part.Set(L"source", source);
            parts.Append(part);
        }
        if (parts.Items().empty()) inner.Set(L"content", text);
        else
        {
            if (!text.empty())
            {
                auto part = Json::Value::MakeObject();
                part.Set(L"type", L"text");
                part.Set(L"text", text);
                parts.Append(part);
            }
            inner.Set(L"content", parts);
        }
        auto message = Json::Value::MakeObject();
        message.Set(L"type", L"user");
        if (!id.empty()) message.Set(L"uuid", id);
        message.Set(L"message", std::move(inner));
        return Line(message);
    }

    std::string Initialize(std::wstring_view requestId)
    {
        auto request = Json::Value::MakeObject();
        request.Set(L"subtype", L"initialize");
        request.Set(L"perTaskStopAffordance", true);
        return Request(requestId, std::move(request));
    }

    namespace
    {
        constexpr wchar_t AskedPlan[] = L"plan";
        /// Others are for things the user has not heard of.
        constexpr std::pair<wchar_t const*, wchar_t const*> Limits[]{ { L"five_hour", L"" }, { L"seven_day", L"" }, { L"seven_day_opus", L"Opus" }, { L"seven_day_sonnet", L"Sonnet" } };
    }

    std::vector<std::wstring> PlanArguments()
    {
        return { L"-p", L"--input-format", L"stream-json", L"--output-format", L"stream-json", L"--verbose", L"--no-session-persistence", L"--strict-mcp-config" };
    }

    std::vector<std::string> PlanQuestion()
    {
        auto request = Json::Value::MakeObject();
        request.Set(L"subtype", L"get_usage");
        // What it says of the user's habits takes long, and is not shown.
        request.Set(L"skip_behaviors", true);
        return { Initialize(L"start"), Request(AskedPlan, std::move(request)) };
    }

    std::optional<std::vector<Usage::Limit>> PlanAnswer(std::string_view line)
    {
        auto message = Json::Parse(Json::FromUtf8(line));
        if (!message || TextOf(*message, L"type") != L"control_response") return std::nullopt;
        auto outer = message->Find(L"response");
        if (!outer || TextOf(*outer, L"request_id") != AskedPlan) return std::nullopt;
        // An error, or paid by use, is an answer too: that there are none.
        std::vector<Usage::Limit> limits;
        auto answer = outer->Find(L"response");
        auto all = answer ? answer->Find(L"rate_limits") : nullptr;
        auto add = [&](std::wstring const& kind, std::wstring const& model, Json::Value const& each)
        {
            auto used = each.Find(L"utilization");
            if (!used || !used->AsNumber() || std::any_of(limits.begin(), limits.end(), [&](auto const& had) { return had.Kind == kind; })) return;
            limits.push_back({ kind, *used->AsNumber(), Time::Parse(TextOf(each, L"resets_at")), model });
        };
        for (auto [kind, model] : Limits)
            if (auto each = all ? all->Find(kind) : nullptr) add(kind, model, *each);
        // The models that have one of their own just now, whichever they are.
        if (auto models = all ? all->Find(L"model_scoped") : nullptr)
            for (auto const& each : models->Items())
                if (auto model = TextOf(each, L"display_name"); !model.empty())
                {
                    auto kind = L"seven_day_" + model;
                    for (auto& letter : kind) letter = static_cast<wchar_t>(std::towlower(letter));
                    add(kind, model, each);
                }
        return limits;
    }

    std::vector<Usage::Limit> LimitsIn(Json::Value const& info)
    {
        std::vector<Usage::Limit> limits;
        auto all = info.Find(L"unifiedWindows");
        auto add = [&](wchar_t const* kind, wchar_t const* model)
        {
            if (auto each = all ? all->Find(kind) : nullptr)
                if (auto used = each->Find(L"utilization"); used && used->AsNumber())
                {
                    // Here it is a share of one, and seconds.
                    auto resets = each->Find(L"resetsAt");
                    limits.push_back({ kind, *used->AsNumber() * 100, resets ? resets->AsNumber().value_or(0) * 1000 : 0, model });
                }
        };
        for (auto [kind, model] : Limits) add(kind, model);
        // For a model that is not named here.
        add(L"seven_day_overage_included", L"");
        return limits;
    }

    std::vector<Chat::Command> CommandsIn(Json::Value const& holder)
    {
        std::vector<Chat::Command> commands;
        if (auto list = holder.Find(L"commands"))
            for (auto const& each : list->Items())
                if (auto name = TextOf(each, L"name"); !name.empty() && !name.starts_with(L"_"))
                    commands.push_back({ name, TextOf(each, L"description"), TextOf(each, L"argumentHint") });
        return commands;
    }

    std::optional<Session> ParseInitialized(std::string_view line, std::wstring_view requestId)
    {
        auto message = Json::Parse(Json::FromUtf8(line));
        if (!message || TextOf(*message, L"type") != L"control_response") return std::nullopt;

        auto outer = message->Find(L"response");
        if (!outer || TextOf(*outer, L"request_id") != requestId || TextOf(*outer, L"subtype") != L"success")
            return std::nullopt;

        auto answer = outer->Find(L"response");
        if (!answer || answer->GetKind() != Json::Value::Kind::Object) return std::nullopt;

        Session session;
        session.Version = TextOf(*answer, L"claude_code_version");
        session.PermissionMode = TextOf(*answer, L"current_permission_mode");
        if (auto models = answer->Find(L"models"))
            for (auto const& model : models->Items())
                if (auto value = TextOf(model, L"value"); !value.empty())
                {
                    Model made{ value, TextOf(model, L"displayName"), TextOf(model, L"description"), TextOf(model, L"resolvedModel") };
                    made.Auto = Json::IsSet(model, L"supportsAutoMode");
                    if (auto levels = model.Find(L"supportedEffortLevels"); levels && Json::IsSet(model, L"supportsEffort"))
                        for (auto const& level : levels->Items())
                            if (auto name = level.AsString()) made.Efforts.push_back(*name);
                    session.Models.push_back(std::move(made));
                }
        session.Commands = CommandsIn(*answer);
        if (auto remote = answer->Find(L"remote_control_available"))
            session.RemoteAvailable = remote->AsBool().value_or(false);
        return session;
    }

    std::optional<bool> SignedIn(std::string_view answer)
    {
        auto told = Json::Parse(Json::FromUtf8(answer));
        auto in = told ? told->Find(L"loggedIn") : nullptr;
        return in ? in->AsBool() : std::nullopt;
    }
}
