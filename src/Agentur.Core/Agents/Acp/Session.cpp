#include "pch.h"
#include "Agents/Acp/Session.h"
#include "Times.h"
#include "Agents/Acp/Tools.h"
#include "Chat/Describe.h"
#include "Chat/Form.h"
#include <algorithm>
#include <cwctype>

namespace Agentur::Core::Agents::Acp
{
    using Chat::Item;
    using Chat::Kind;
    using Chat::State;
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        constexpr double AuthRequired = -32000, NotSupported = -32601;
        constexpr wchar_t ModeCategory[] = L"mode", ModelCategory[] = L"model", EffortCategory[] = L"thought_level", AskCategory[] = L"permissions";

        std::string Line(Value const& message) { return Json::ToUtf8(Json::WriteCompact(message)); }

        Value Rpc()
        {
            auto message = Value::MakeObject();
            message.Set(L"jsonrpc", L"2.0");
            return message;
        }

        Value Only(wchar_t const* name, Value value)
        {
            auto object = Value::MakeObject();
            object.Set(name, std::move(value));
            return object;
        }

        std::wstring Tail(std::wstring const& value) { return value.substr(value.find_last_of(L"#/") + 1); }

        /// The mode that is neither planning nor anything else: Copilot's
        /// "agent", OpenCode's "build".
        bool IsUsual(std::wstring const& mode) { return mode == L"agent" || mode == L"build"; }

        /// Under which the room of a model is kept, beside Claude's models.
        /// OpenCode's say whose they are already: "opencode/big-pickle".
        std::wstring RoomKey(std::wstring const& model) { return model.find(L'/') == std::wstring::npos ? L"copilot/" + model : model; }

        Value const* CopilotsOwn(Value const& from)
        {
            auto meta = from.Find(L"_meta");
            return meta ? meta->Find(L"github.com/copilot") : nullptr;
        }

        bool IsPath(std::wstring const& text) { return text.size() > 3 && iswalpha(text[0]) && text[1] == L':' && (text[2] == L'\\' || text[2] == L'/'); }

        /// Words for not being signed in differ from place to place.
        bool IsSignIn(std::wstring text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
            for (auto sign : { L"/login", L"copilot login", L"auth login", L"not logged in", L"not signed in", L"authentication required", L"no authentication", L"not authenticated" })
                if (text.find(sign) != std::wstring::npos) return true;
            return false;
        }

        std::wstring ErrorIn(Value const& error)
        {
            auto text = TextOf(error, L"message");
            if (auto data = error.Find(L"data"))
            {
                auto more = data->AsString().value_or(TextOf(*data, L"message"));
                if (!more.empty() && more != text) text += (text.empty() ? L"" : L"\n") + more;
            }
            return text;
        }
    }

    std::vector<std::wstring> Arguments() { return { L"--acp", L"--stdio", L"--no-auto-update" }; }

    std::vector<std::wstring> PlanArguments() { return { L"--headless", L"--stdio", L"--no-auto-update" }; }

    std::vector<std::string> PlanQuestion()
    {
        auto message = Message(1, L"account.getQuota", Value::MakeObject());
        // One more, for the line ending that is written after it.
        return { "Content-Length: " + std::to_string(message.size() + 1) + "\r\n\r\n" + message };
    }

    std::optional<std::vector<Usage::Limit>> PlanAnswer(std::string& heard)
    {
        constexpr std::string_view Length = "Content-Length:";
        for (;;)
        {
            auto end = heard.find("\r\n\r\n"), at = heard.find(Length);
            if (end == std::string::npos || at > end) return std::nullopt;
            auto size = std::strtoull(heard.c_str() + at + Length.size(), nullptr, 10);
            if (heard.size() - end - 4 < size) return std::nullopt;
            auto message = Json::Parse(Json::FromUtf8(std::string_view(heard).substr(end + 4, size)));
            heard.erase(0, end + 4 + size);
            auto id = message ? message->Find(L"id") : nullptr;
            if (!id || id->AsInt() != 1 || message->Find(L"method")) continue;

            std::vector<Usage::Limit> limits;
            auto result = message->Find(L"result");
            auto all = result ? result->Find(L"quotaSnapshots") : nullptr;
            // Completions are for editors.
            for (auto kind : { L"premium_interactions", L"chat" })
                if (auto each = all ? all->Find(kind) : nullptr; each && Json::IsSet(*each, L"hasQuota") && !Json::IsSet(*each, L"isUnlimitedEntitlement"))
                    if (auto left = each->Find(L"remainingPercentage"); left && left->AsNumber())
                        limits.push_back({ kind, 100 - *left->AsNumber(), Time::Parse(TextOf(*each, L"resetDate")) });
            return limits;
        }
    }

    std::string Message(int id, wchar_t const* method, Value params)
    {
        auto message = Rpc();
        if (id) message.Set(L"id", id);
        message.Set(L"method", method);
        message.Set(L"params", std::move(params));
        return Line(message);
    }

    std::string Initialize(int id)
    {
        auto about = Value::MakeObject();
        about.Set(L"name", L"agentur");
        about.Set(L"title", L"Agentur");
        about.Set(L"version", L"0.1");
        auto forms = Value::MakeObject();
        forms.Set(L"form", Value::MakeObject());
        forms.Set(L"url", Value::MakeObject());
        auto params = Value::MakeObject();
        params.Set(L"protocolVersion", 1);
        params.Set(L"clientInfo", about);
        params.Set(L"clientCapabilities", Only(L"elicitation", forms));
        return Message(id, L"initialize", params);
    }

    // ------------------------------------------------------------ to Copilot

    int Session::Ask(wchar_t const* method, Value params)
    {
        m_send(Message(++m_asked, method, std::move(params)));
        return m_asked;
    }

    void Session::Reply(Value const& id, Value result)
    {
        auto message = Rpc();
        message.Set(L"id", id);
        message.Set(L"result", std::move(result));
        m_send(Line(message));
    }

    Value Session::About() const { return Only(L"sessionId", m_id); }

    void Session::Start()
    {
        m_ready = m_broken = m_prompting = m_denied = false;
        m_settling = m_asked = 0;
        m_waiting.clear();
        m_options.clear();
        m_writing.clear();
        m_agents.clear();
        m_replay.reset();
        // Each time: the process begins as the user's own settings say.
        m_modeChosen = true;
        m_modelChosen = !m_model.empty();
        m_effortChosen = !m_effort.empty();
        m_send(Initialize(++m_asked));
        m_waiting[m_asked] = L"initialize";
    }

    void Session::Say(Agents::Message message)
    {
        AddSaid(message);
        m_working = true;
        m_stopping = false;
        m_saidSomething = false;
        m_unsent.push_back(std::move(message));
        Pump();
    }

    void Session::Pump()
    {
        if (!m_ready || m_settling || m_prompting || m_unsent.empty()) return;
        auto message = std::move(m_unsent.front());
        m_unsent.pop_front();
        auto prompt = Value::MakeArray();
        for (auto const& file : message.Files)
        {
            if (file.Data.empty()) continue;
            auto picture = Value::MakeObject();
            picture.Set(L"type", L"image");
            picture.Set(L"mimeType", file.Media);
            picture.Set(L"data", file.Data);
            prompt.Append(picture);
        }
        if (!message.Text.empty())
        {
            auto part = Value::MakeObject();
            part.Set(L"type", L"text");
            part.Set(L"text", message.Text);
            prompt.Append(part);
        }
        for (auto const& file : message.Files)
        {
            if (!file.Data.empty()) continue;
            auto link = Value::MakeObject();
            link.Set(L"type", L"resource_link");
            link.Set(L"uri", FileUri(file.Path));
            link.Set(L"name", file.Name);
            prompt.Append(link);
        }
        auto params = About();
        params.Set(L"prompt", prompt);
        m_prompting = true;
        m_waiting[Ask(L"session/prompt", params)] = L"prompt";
    }

    bool Session::Answer(std::wstring const& id, Value const& answer)
    {
        auto open = m_requests.find(id);
        auto item = Find(id);
        if (open == m_requests.end() || !item) return false;
        auto choice = TextOf(answer, L"choice"), text = TextOf(answer, L"text");
        auto kept = Only(L"choice", choice);
        auto state = State::Done;
        auto result = Value::MakeObject();

        if (open->second.Form)
        {
            if (choice != L"accept" && choice != L"decline") return false;
            result.Set(L"action", choice);
            if (choice == L"decline") state = State::Denied;
            else if (TextOf(item->Input, L"mode") != L"url")
            {
                auto content = Chat::Form::Read(item->Input).Take(answer);
                if (!content) return false;
                kept.Set(L"content", *content);
                result.Set(L"content", std::move(*content));
            }
        }
        else
        {
            auto kind = choice == L"allow" ? L"allow_once" : choice == L"always" ? L"allow_always" : choice == L"deny" ? L"reject_once" : L"";
            auto option = open->second.Choices.find(kind);
            auto outcome = Value::MakeObject();
            if (choice == L"deny")
            {
                state = State::Denied;
                m_denied = true;
                // It has no way to be told why: Copilot ends the turn, and
                // then this is what the user says next.
                m_after = text;
            }
            else if (option == open->second.Choices.end()) return false;
            outcome.Set(L"outcome", option == open->second.Choices.end() ? L"cancelled" : L"selected");
            if (option != open->second.Choices.end()) outcome.Set(L"optionId", option->second);
            result.Set(L"outcome", outcome);
        }
        Reply(open->second.RequestId, std::move(result));
        item->Output = std::move(kept);
        Finish(*item, state);
        m_requests.erase(open);
        return true;
    }

    void Session::Cancel()
    {
        for (auto const& [id, open] : m_requests)
        {
            Reply(open.RequestId, open.Form ? Only(L"action", L"cancel") : Only(L"outcome", Only(L"outcome", L"cancelled")));
            if (auto item = Find(id)) Finish(*item, State::Withdrawn);
        }
        m_requests.clear();
    }

    void Session::Stop()
    {
        if (!m_working) return;
        m_after.clear();
        m_stopping = true;
        if (!m_prompting)
        {
            // Said before the process was ready, so never sent.
            m_unsent.clear();
            Notice(L"stopped");
            EndTurn(State::Stopped);
            m_stopping = false;
            return;
        }
        m_send(Message(0, L"session/cancel", About()));
        Cancel();
    }

    // --------------------------------------------------------------- choices

    Session::Option const* Session::Of(wchar_t const* category) const
    {
        for (auto const& option : m_options)
            if (option.Category == category) return &option;
        return nullptr;
    }

    std::vector<Agents::Model> Session::Models() const
    {
        std::vector<Agents::Model> models;
        auto option = Of(ModelCategory);
        if (!option) return models;
        models = option->Values;
        // The levels are said for the model in use only.
        if (auto effort = Of(EffortCategory))
            for (auto& model : models)
                if (model.Value == option->Current)
                    for (auto const& level : effort->Values) model.Efforts.push_back(level.Value);
        return models;
    }

    std::vector<Agents::Mode> Session::Modes() const
    {
        std::vector<Agents::Mode> modes{ { L"default", {} } };
        auto mode = Of(ModeCategory), ask = Of(AskCategory);
        auto add = [&](Agents::Mode const& each) { if (std::find_if(modes.begin(), modes.end(), [&](auto const& m) { return m.Value == each.Value; }) == modes.end()) modes.push_back(each); };
        if (mode)
            for (auto const& each : mode->Values)
            {
                auto name = Tail(each.Value);
                if (name == L"plan") add({ L"plan", {} });
                else if (!IsUsual(name) && name != L"autopilot") add({ each.Value, each.Name });
            }
        if (ask && std::any_of(ask->Values.begin(), ask->Values.end(), [](auto const& each) { return each.Value == L"auto"; })) add({ L"auto", {} });
        if (ask && std::any_of(ask->Values.begin(), ask->Values.end(), [](auto const& each) { return each.Value == L"on"; })) add({ L"bypassPermissions", {} });
        if (!m_mode.empty()) add({ m_mode, {} });
        return modes;
    }

    void Session::TakeOptions(Value const& holder)
    {
        auto list = holder.Find(L"configOptions");
        if (!list) return;
        m_options.clear();
        for (auto const& each : list->Items())
        {
            Option option{ TextOf(each, L"id"), TextOf(each, L"category"), TextOf(each, L"currentValue"), {} };
            std::function<void(Value const&)> take = [&](Value const& values)
            {
                for (auto const& value : values.Items())
                {
                    if (auto group = value.Find(L"options")) take(*group);
                    else option.Values.push_back({ TextOf(value, L"value"), TextOf(value, L"name"), TextOf(value, L"description") });
                }
            };
            if (auto values = each.Find(L"options")) take(*values);
            m_options.push_back(std::move(option));
        }
        SeeOptions();
    }

    /// As it is now, unless something else is on its way.
    void Session::SeeOptions()
    {
        if (m_settling) return;
        if (auto model = Of(ModelCategory); model && !m_modelChosen)
        {
            if (std::exchange(m_model, model->Current) != model->Current) m_context.Forget();
            m_context.Model = RoomKey(m_model);
        }
        if (!m_effortChosen)
        {
            auto effort = Of(EffortCategory);
            m_effortInUse = effort ? effort->Current : L"";
        }
        if (auto mode = Of(ModeCategory); mode && !m_modeChosen)
        {
            auto ask = Of(AskCategory);
            auto name = Tail(mode->Current);
            m_mode = name == L"autopilot" || (ask && ask->Current == L"on") ? L"bypassPermissions"
                     : name == L"plan"                                      ? L"plan"
                     : !IsUsual(name)                                       ? mode->Current
                     : ask && ask->Current == L"auto"                       ? L"auto"
                                                                            : L"default";
        }
    }

    void Session::Choose(wchar_t const* category, std::wstring const& value)
    {
        auto option = Of(category);
        if (!option) return;
        auto wanted = std::find_if(option->Values.begin(), option->Values.end(), [&](auto const& each)
        {
            return each.Value == value || Tail(each.Value) == value || (IsUsual(value) && IsUsual(Tail(each.Value)));
        });
        if (wanted == option->Values.end() || wanted->Value == option->Current) return;
        auto params = About();
        params.Set(L"configId", option->Id);
        params.Set(L"value", wanted->Value);
        ++m_settling;
        m_waiting[Ask(L"session/set_config_option", params)] = L"option";
    }

    void Session::SendChoices()
    {
        if (m_options.empty()) return;
        if (std::exchange(m_modeChosen, false))
        {
            auto mode = m_mode.empty() || m_mode == L"manual" ? std::wstring(L"default") : m_mode;
            bool known = mode == L"default" || mode == L"auto" || mode == L"bypassPermissions" || mode == L"acceptEdits";
            // The asking first: planning with nothing asked is not planning.
            Choose(AskCategory, mode == L"auto" ? L"auto" : mode == L"bypassPermissions" ? L"on" : L"off");
            Choose(ModeCategory, known ? std::wstring(L"agent") : mode);
        }
        if (m_prompting) return;
        if (std::exchange(m_modelChosen, false)) Choose(ModelCategory, m_model);
        if (std::exchange(m_effortChosen, false)) Choose(EffortCategory, m_effort);
    }

    void Session::SetModel(std::wstring const& model)
    {
        if (std::exchange(m_model, model) != model) m_context.Forget();
        m_context.Model = RoomKey(model);
        m_modelChosen = true;
        if (m_ready) SendChoices();
    }

    void Session::SetEffort(std::wstring const& effort)
    {
        m_effort = m_effortInUse = effort;
        m_effortChosen = true;
        if (m_ready) SendChoices();
    }

    void Session::SetMode(std::wstring const& mode)
    {
        m_mode = mode;
        m_modeChosen = true;
        if (m_ready) SendChoices();
    }

    // ---------------------------------------------------------- from Copilot

    void Session::Receive(std::string_view line)
    {
        auto message = Json::Parse(Json::FromUtf8(line));
        if (!message || message->GetKind() != Value::Kind::Object) return;
        // Its requests are numbered as ours are: only one that asks for
        // something has a method.
        auto method = TextOf(*message, L"method");
        if (method.empty())
        {
            if (message->Find(L"id")) OnResponse(*message);
            return;
        }
        if (message->Find(L"id")) return OnRequest(*message);
        auto params = message->Find(L"params");
        auto update = params ? params->Find(L"update") : nullptr;
        if (method != L"session/update" || !update) return;
        if (!m_id.empty() && TextOf(*params, L"sessionId") != m_id) return;
        if (m_replay && TextOf(*update, L"sessionUpdate") != L"available_commands_update") m_replay->OnUpdate(*update);
        else OnUpdate(*update);
    }

    void Session::OnResponse(Value const& message)
    {
        auto id = message.Find(L"id")->AsInt().value_or(0);
        auto found = m_waiting.find(id);
        if (found == m_waiting.end()) return;
        auto about = found->second;
        m_waiting.erase(found);
        auto result = message.Find(L"result"), error = message.Find(L"error");

        if (about == L"initialize")
        {
            if (!result) return OnNotBegun(error ? *error : Value{});
            auto params = m_id.empty() ? Value::MakeObject() : About();
            params.Set(L"cwd", m_folder);
            params.Set(L"mcpServers", Value::MakeArray());
            if (!m_id.empty())
            {
                m_replay = std::make_unique<Session>([](std::string const&) { return false; });
                m_replay->m_isReplay = true;
                m_replay->m_replayed = 1;
                m_replay->m_run = m_run + L"r";
            }
            m_waiting[Ask(m_id.empty() ? L"session/new" : L"session/load", params)] = L"begin";
        }
        else if (about == L"begin")
        {
            if (result) OnBegun(*result);
            else OnNotBegun(error ? *error : Value{});
        }
        else if (about == L"option")
        {
            --m_settling;
            if (result) TakeOptions(*result);
            // Refused: then it is as it was, and shown so.
            else SeeOptions();
            if (m_settling) return;
            m_ready = true;
            Pump();
        }
        else if (about == L"prompt") OnPrompted(message);
    }

    void Session::OnBegun(Value const& result)
    {
        if (auto id = TextOf(result, L"sessionId"); !id.empty()) m_id = id;
        if (m_replay) Merge();
        TakeOptions(result);
        SendChoices();
        if (m_settling) return;
        TakeOptions(result);
        m_ready = true;
        Pump();
    }

    void Session::OnNotBegun(Value const& error)
    {
        m_broken = true;
        m_replay.reset();
        m_unsent.clear();
        auto text = ErrorIn(error);
        auto code = error.Find(L"code");
        bool signIn = (code && code->AsNumber() == AuthRequired) || IsSignIn(text);
        Notice(signIn ? L"signIn" : L"notStarted", text, {}, State::Failed);
        EndTurn(State::Stopped);
    }

    void Session::Failed(std::wstring const& text, double code)
    {
        Notice(code == AuthRequired || IsSignIn(text) ? L"signIn" : L"failed", text, {}, State::Failed);
    }

    void Session::OnPrompted(Value const& message)
    {
        m_prompting = false;
        auto result = message.Find(L"result"), error = message.Find(L"error");
        auto reason = result ? TextOf(*result, L"stopReason") : L"";
        bool denied = std::exchange(m_denied, false);
        bool stopped = m_stopping || (reason == L"cancelled" && !denied);
        if (stopped) Notice(L"stopped");
        else if (error)
        {
            auto code = error->Find(L"code");
            Failed(ErrorIn(*error), code ? code->AsNumber().value_or(0) : 0);
        }
        else if (reason == L"refusal") Notice(L"refused", {}, {}, State::Failed);
        else if (reason == L"max_tokens" || reason == L"max_turn_requests") Notice(L"failed", {}, {}, State::Failed);
        m_stopping = false;
        m_saidSomething = false;
        EndTurn(stopped || error ? State::Stopped : State::Done);
        if (auto after = std::exchange(m_after, {}); !after.empty()) Say(std::move(after));
        else Pump();
    }

    void Session::EndTurn(State state)
    {
        m_working = !m_unsent.empty();
        m_writing.clear();
        m_own.clear();
        for (auto const& [id, open] : m_requests)
            if (auto item = Find(id)) Finish(*item, State::Withdrawn);
        m_requests.clear();
        for (auto& item : m_items)
            if (item.State == State::Running) Finish(item, state);
        if (m_ready) SendChoices();
    }

    void Session::OnRequest(Value const& message)
    {
        auto method = TextOf(message, L"method");
        auto const& id = *message.Find(L"id");
        auto params = message.Find(L"params");
        if (params && method == L"session/request_permission") return OnPermission(id, *params);
        if (params && method == L"elicitation/create") return OnForm(id, *params);
        auto error = Value::MakeObject();
        error.Set(L"code", NotSupported);
        error.Set(L"message", L"Method not found");
        auto reply = Rpc();
        reply.Set(L"id", id);
        reply.Set(L"error", error);
        m_send(Line(reply));
    }

    void Session::OnPermission(Value const& id, Value const& params)
    {
        auto asked = params.Find(L"toolCall");
        Value const none;
        auto const& about = asked ? *asked : none;
        auto raw = about.Find(L"rawInput");

        Item item;
        item.Id = NewId(L"request:");
        item.Kind = Kind::Request;
        item.State = State::Open;
        Tools::Take(item, about);
        // The call says more of itself than the request for it does.
        if (auto call = Find(TextOf(about, L"toolCallId")); call && !call->Name.empty())
        {
            item.Parent = call->Parent;
            item.Name = call->Name;
            item.Input = call->Input;
        }
        item.Details = Value::MakeObject();
        std::vector<std::wstring> commands;
        if (raw)
            for (auto const& [name, value] : raw->Members())
            {
                if (name == L"diff") item.Details.Set(L"structuredPatch", Tools::HunksIn(value.AsString().value_or(L"")));
                else if (name == L"fileName")
                {
                    if (item.Name != L"Edit" && item.Name != L"Write") item.Name = L"Edit";
                    item.Input.Set(L"file_path", value);
                }
                else if (name == L"commands")
                {
                    for (auto const& each : value.Items())
                        if (auto command = each.AsString()) commands.push_back(*command);
                }
                // OpenCode's: the folder, said above the command already, and
                // the file from its folder, which is there in full.
                else if (name == L"cwd" || (name == L"path" && item.Input.Find(L"file_path"))) continue;
                // It is what the user answers for: nothing in it is left out.
                else if (name == L"command" || !item.Input.Find(name))
                {
                    // Such as a path that is there under another name.
                    bool same = false;
                    if (auto text = value.AsString(); text && name != L"command")
                        for (auto const& [known, had] : item.Input.Members()) same = same || had.AsString() == text;
                    if (!same) item.Input.Set(name, value);
                }
            }

        Open open{ id };
        if (auto options = params.Find(L"options"))
            for (auto const& option : options->Items()) open.Choices[TextOf(option, L"kind")] = TextOf(option, L"optionId");
        if (open.Choices.contains(L"allow_always"))
        {
            // What it comes to was tried out: every command that begins with
            // the same program, every edit, or the one tool; and for as long
            // as the conversation lives, in later processes too.
            auto always = Value::MakeObject();
            auto names = Value::MakeArray();
            for (auto const& command : commands) names.Append(command);
            if (item.Name == L"PowerShell" && !commands.empty()) always.Set(L"commands", names);
            else if (item.Name == L"Edit" || item.Name == L"Write") always.Set(L"edits", true);
            else if (item.Name.starts_with(L"mcp__")) always.Set(L"tool", item.Name);
            if (!always.Members().empty()) item.Details.Set(L"always", always);
        }
        m_working = true;
        m_requests[item.Id] = std::move(open);
        Add(std::move(item));
    }

    void Session::OnForm(Value const& id, Value const& params)
    {
        Item item;
        item.Id = NewId(L"request:");
        item.Kind = Kind::Request;
        item.State = State::Open;
        item.Name = L"elicitation";
        item.Input = Value::MakeObject();
        auto message = TextOf(params, L"message");
        // "MCP server rooms:", a line of its own above the server's words.
        constexpr std::wstring_view from = L"MCP server ";
        if (message.starts_with(from))
            if (auto colon = message.find(L":\n"); colon != std::wstring::npos)
            {
                item.Input.Set(L"mcp_server_name", message.substr(from.size(), colon - from.size()));
                message = message.substr((std::min)(message.size(), message.find_first_not_of(L"\r\n", colon + 1)));
            }
        item.Input.Set(L"message", message);
        item.Input.Set(L"mode", TextOf(params, L"mode"));
        if (auto url = TextOf(params, L"url"); !url.empty()) item.Input.Set(L"url", url);
        if (auto schema = params.Find(L"requestedSchema"))
        {
            auto wanted = *schema;
            if (auto call = Find(TextOf(params, L"toolCallId")); call && call->Name == L"AskUserQuestion")
            {
                item.Input.Set(L"own", true);
                // Copilot leaves out on the way what has to be answered, and
                // how much and how many it may be.
                auto asked = call->Input.Find(L"requestedSchema");
                if (auto whole = asked ? asked->Find(L"properties") : nullptr)
                    if (auto sent = wanted.Find(L"properties"))
                    {
                        auto properties = *sent;
                        for (auto const& [name, each] : sent->Members())
                            if (auto one = whole->Find(name); one && TextOf(*one, L"type") == TextOf(each, L"type")) properties.Set(name, *one);
                        wanted.Set(L"properties", properties);
                    }
                if (auto required = asked ? asked->Find(L"required") : nullptr; required && !wanted.Find(L"required")) wanted.Set(L"required", *required);
            }
            item.Input.Set(L"requested_schema", wanted);
        }
        m_working = true;
        m_requests[item.Id] = Open{ id, {}, true };
        Add(std::move(item));
    }

    std::wstring Session::ParentOf(Value const& update)
    {
        auto own = CopilotsOwn(update);
        auto agent = own ? TextOf(*own, L"agentId") : L"";
        if (agent.empty()) return {};
        if (auto known = m_agents.find(agent); known != m_agents.end()) return known->second;
        // Nothing says which call it is; the last one that has none.
        for (auto item = m_items.rbegin(); item != m_items.rend(); ++item)
            if (item->Name == L"Agent" && item->Kind == Kind::Activity &&
                std::none_of(m_agents.begin(), m_agents.end(), [&](auto const& each) { return each.second == item->Id; }))
                return m_agents[agent] = item->Id;
        return {};
    }

    void Session::EndWords(std::wstring const& parent, std::wstring const& but)
    {
        auto writing = m_writing.find(parent);
        if (writing == m_writing.end() || writing->second == but) return;
        if (auto item = Find(writing->second); item && item->State == State::Running) Finish(*item, State::Done);
        m_writing.erase(writing);
    }

    void Session::OnUpdate(Value const& update)
    {
        auto type = TextOf(update, L"sessionUpdate");
        if (type == L"agent_message_chunk") OnWords(update, Kind::Answer);
        else if (type == L"agent_thought_chunk") OnWords(update, Kind::Thinking);
        else if (type == L"tool_call" || type == L"tool_call_update") OnToolCall(update);
        else if (type == L"user_message_chunk")
        {
            if (m_isReplay) OnUserWords(update);
        }
        else if (type == L"plan")
        {
            auto list = Value::MakeArray();
            if (auto entries = update.Find(L"entries"))
                for (auto const& entry : entries->Items()) list.Append(entry);
            KeepTodo(std::move(list), {});
        }
        else if (type == L"config_option_update") TakeOptions(update);
        else if (type == L"session_info_update")
        {
            if (auto title = TextOf(update, L"title"); !title.empty()) m_title = title;
        }
        else if (type == L"usage_update")
        {
            // A sub-agent's come too, and do not say that they are.
            if (std::any_of(m_items.begin(), m_items.end(), [](auto const& each) { return each.Name == L"Agent" && each.State == State::Running; })) return;
            auto used = update.Find(L"used"), size = update.Find(L"size");
            m_context.Used = used ? used->AsNumber().value_or(0) : 0;
            m_context.At = m_now();
            if (auto room = size ? size->AsNumber().value_or(0) : 0; room > 0) m_rooms[m_context.Model] = room;
        }
        else if (type == L"available_commands_update")
        {
            m_commands.clear();
            if (auto commands = update.Find(L"availableCommands"))
                for (auto const& each : commands->Items())
                {
                    auto input = each.Find(L"input");
                    if (auto name = TextOf(each, L"name"); !name.empty()) m_commands.push_back({ name, TextOf(each, L"description"), input ? TextOf(*input, L"hint") : L"" });
                }
        }
        // The mode, which is among the options too.
        else if (type != L"current_mode_update") Other(type, update);
    }

    void Session::OnUserWords(Value const& update)
    {
        auto content = update.Find(L"content");
        auto text = content ? TextOf(*content, L"text") : L"";
        if (text.empty()) return;
        // Each comes whole: two in a row are two, the first without an answer.
        EndWords({}, {});
        Item item;
        item.Id = NewId(L"u");
        item.Kind = Kind::User;
        if (auto files = TakeFiles(text); !files.empty())
        {
            item.Details = Value::MakeObject();
            item.Details.Set(L"files", Agents::Message::ToJson(files));
        }
        item.Text = text;
        Add(std::move(item));
    }

    void Session::OnWords(Value const& update, Kind kind)
    {
        auto content = update.Find(L"content");
        auto text = content ? TextOf(*content, L"text") : L"";
        if (content && TextOf(*content, L"type") == L"resource_link") text = TextOf(*content, L"uri");
        auto message = TextOf(update, L"messageId");
        if (message.empty())
        {
            // A thought that is no one's: the name of the task it is at.
            if (kind == Kind::Answer) OnOwnWords(text);
            return;
        }
        if (text.empty()) return;
        auto parent = ParentOf(update);
        auto id = (kind == Kind::Answer ? L"m:" : L"t:") + message;
        EndWords(parent, id);
        m_own.clear();
        auto item = Find(id);
        if (!item || item->State != State::Running)
        {
            Item made;
            if (item) made = *item;
            made.Id = id;
            made.Parent = parent;
            made.Kind = kind;
            made.State = State::Running;
            item = &Add(std::move(made));
        }
        m_writing[parent] = id;
        item->Text += text;
        Touch(id);
        if (kind == Kind::Answer && parent.empty()) m_saidSomething = true;
    }

    /// What Copilot says itself, not the model: how it goes, in English and
    /// with a word in front, or the answer to a command such as /context.
    void Session::OnOwnWords(std::wstring const& text)
    {
        if (text.empty()) return;
        if (text.starts_with(L"Info: "))
        {
            auto about = text.substr(6);
            if (about.starts_with(L"Operation cancelled") || IsPath(about)) return;
            // Trying once more, said each time.
            if (!m_items.empty() && m_items.back().Name == L"says" && m_items.back().Text == about) return;
            Notice(L"says", about);
            return;
        }
        if (text.starts_with(L"Warning: "))
        {
            Notice(L"says", text.substr(9));
            return;
        }
        if (text.starts_with(L"Error: ")) return Failed(text.substr(7));
        EndWords({}, {});
        auto item = Find(m_own);
        if (m_own.empty() || !item)
        {
            Item made;
            made.Id = m_own = NewId(L"m");
            made.Kind = Kind::Answer;
            made.State = State::Running;
            item = &Add(std::move(made));
        }
        item->Text += text;
        Touch(item->Id);
        m_saidSomething = true;
    }

    void Session::OnToolCall(Value const& update)
    {
        auto id = TextOf(update, L"toolCallId");
        if (id.empty()) return;
        auto parent = ParentOf(update);
        auto existing = Find(id);
        Item item;
        if (existing) item = *existing;
        else
        {
            EndWords(parent, {});
            m_own.clear();
            item.Id = id;
            item.Parent = parent;
            item.Kind = Kind::Activity;
            item.State = State::Running;
        }
        if (!existing || update.Find(L"rawInput") || (update.Find(L"title") && item.Input.Members().empty()))
        {
            Tools::Take(item, update);
            // Kept for what it holds, not shown.
            item.Removed = Chat::IsHidden(item.Name);
        }
        auto status = TextOf(update, L"status");
        if (status != L"completed" && status != L"failed")
        {
            // Pieces of its output meanwhile, which come whole at the end.
            if (!existing || update.Find(L"rawInput")) Add(std::move(item));
            return;
        }
        Tools::Finish(item, update);
        if (item.Kind == Kind::Activity && m_stopping && item.State == State::Failed) item.State = State::Stopped;
        Cut(item.Text);
        item.Ended = m_now();
        Add(std::move(item));
    }

    // -------------------------------------------------------- taken up again

    void Session::Merge()
    {
        auto replay = std::exchange(m_replay, nullptr);
        auto& theirs = replay->m_items;
        for (auto& item : theirs)
            if (item.State == State::Running) item.State = item.Kind == Kind::Activity ? State::Stopped : State::Done;
        if (!replay->m_title.empty()) m_title = replay->m_title;

        // The last thing in both, and what the user said here after it.
        size_t from = 0;
        std::deque<std::wstring> said;
        // Without what was said just now, which it cannot have.
        auto end = m_items.end();
        for (auto left = m_unsent.size(); left > 0 && end != m_items.begin();)
            if ((--end)->Kind == Kind::User) --left;
        bool any = false, had = std::any_of(m_items.begin(), end, [](auto const& each) { return each.Kind == Kind::User || each.Kind == Kind::Answer; });
        for (size_t i = theirs.size(); i-- > 0 && !any;)
        {
            auto known = m_items.end();
            if (theirs[i].Kind == Kind::Answer || theirs[i].Kind == Kind::Activity)
                known = std::find_if(m_items.begin(), m_items.end(), [&](auto const& each) { return each.Id == theirs[i].Id; });
            if (known == m_items.end()) continue;
            any = true;
            from = i + 1;
            for (auto each = known + 1; each < end; ++each)
                // Nothing tells of a picture without words.
                if (each->Kind == Kind::User && !(each->Text.empty() && each->Details.IsNull())) said.push_back(each->Text);
        }
        if (!any && had)
        {
            // Nothing was answered yet, or what was is not in it any more.
            from = theirs.size();
            auto last = std::find_if(std::make_reverse_iterator(end), m_items.rend(), [](auto const& each) { return each.Kind == Kind::User; });
            if (last != m_items.rend())
                for (size_t i = 0; i < theirs.size(); ++i)
                    if (theirs[i].Kind == Kind::User && theirs[i].Text == last->Text) from = i + 1;
        }

        std::vector<Item> added;
        for (auto i = from; i < theirs.size(); ++i)
        {
            auto& item = theirs[i];
            if (item.Kind == Kind::User && !said.empty() && said.front() == item.Text)
            {
                said.pop_front();
                continue;
            }
            added.push_back(std::move(item));
        }
        if (std::none_of(added.begin(), added.end(), [](auto const& each) { return !each.Removed; })) return;

        // Said here while it was being fetched: it comes after all of that.
        std::vector<Item> waiting;
        for (size_t left = m_unsent.size(), i = m_items.size(); left > 0 && i-- > 0;)
            if (m_items[i].Kind == Kind::User)
            {
                waiting.insert(waiting.begin(), m_items[i]);
                m_items[i].Removed = true;
                Touch(m_items[i].Id);
                --left;
            }
        for (auto& item : added) Add(std::move(item));
        for (auto& item : waiting)
        {
            item.Id = NewId(L"u");
            Add(std::move(item));
        }
    }

    void Session::Ended(std::wstring_view errors)
    {
        bool wasReady = m_ready;
        bool interrupted = m_working && !m_stopping;
        m_ready = m_prompting = false;
        m_settling = 0;
        m_unsent.clear();
        m_waiting.clear();
        m_after.clear();
        m_replay.reset();
        if (interrupted || (!wasReady && !m_broken))
        {
            auto text = std::wstring(errors);
            Notice(IsSignIn(text) ? L"signIn" : wasReady ? L"ended" : L"notStarted", text, {}, State::Failed);
        }
        m_stopping = false;
        EndTurn(State::Stopped);
    }
}
