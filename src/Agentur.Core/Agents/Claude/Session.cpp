#include "pch.h"
#include "Agents/Claude/Session.h"
#include "Chat/Describe.h"
#include "Chat/Form.h"
#include "Lines.h"
#include "Times.h"
#include <objbase.h>
#include <algorithm>

namespace Agentur::Core::Agents::Claude
{
    using Chat::Item;
    using Chat::Kind;
    using Chat::State;
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        Value Subtype(wchar_t const* name)
        {
            auto request = Value::MakeObject();
            request.Set(L"subtype", name);
            return request;
        }

        /// What a tool returned, less what the chat has no use for: the whole
        /// file before a change can be megabytes.
        Value Kept(Value const& result)
        {
            if (result.GetKind() == Value::Kind::String) return {};
            if (result.GetKind() != Value::Kind::Object) return result;
            auto kept = Value::MakeObject();
            for (auto const& [name, value] : result.Members())
            {
                if (name == L"originalFile" || name == L"prompt" || name == L"base64") continue;
                if (auto text = value.AsString(); text && text->size() > MostOutput)
                {
                    Cut(*text);
                    kept.Set(name, *text);
                }
                else kept.Set(name, value);
            }
            return kept;
        }

        /// Kinds of message that say nothing the user needs to see.
        bool IsSilent(std::wstring_view type)
        {
            constexpr std::wstring_view silent[]{
                L"keep_alive", L"tool_progress", L"tool_use_summary", L"thinking_tokens", L"hook_started",
                L"hook_progress", L"session_state_changed", L"vcs_state_changed", L"files_persisted", L"memory_recall",
                L"mirror_error", L"worker_shutting_down", L"elicitation_complete", L"control_request_progress", L"plugin_install",
                L"background_tasks_changed", L"active_goal", L"transcript_mirror", L"streamlined_text", L"post_turn_summary" };
            return std::find(std::begin(silent), std::end(silent), type) != std::end(silent);
        }
    }

    std::vector<Agents::Mode> Session::Modes() const
    {
        std::vector<Agents::Mode> modes{ { L"default", {} }, { L"acceptEdits", {} }, { L"plan", {} } };
        auto model = std::find_if(m_about.Models.begin(), m_about.Models.end(), [&](auto const& each) { return each.Value == (m_model.empty() ? L"default" : m_model); });
        if (model != m_about.Models.end() && model->Auto) modes.push_back({ L"auto", {} });
        modes.push_back({ L"bypassPermissions", {} });
        // One of the agent's own, that somebody else chose.
        auto now = m_mode.empty() || m_mode == L"manual" ? std::wstring(L"default") : m_mode;
        if (std::find(modes.begin(), modes.end(), Agents::Mode{ now, {} }) == modes.end()) modes.push_back({ now, {} });
        return modes;
    }

    // ------------------------------------------------------- to Claude Code

    static std::wstring NewUuid()
    {
        GUID id{};
        wchar_t name[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40)) return {};
        std::wstring text(name + 1, 36);
        for (auto& letter : text) letter = static_cast<wchar_t>(std::towlower(letter));
        return text;
    }

    std::wstring Session::Send(Value request)
    {
        auto id = NewId(L"a");
        m_send(Control::Request(id, std::move(request)));
        return id;
    }

    void Session::Start()
    {
        m_ready = m_broken = false;
        m_asked.clear();
        m_message.clear();
        m_blocks.clear();
        // The process was started with these.
        m_modelChosen = m_effortChosen = m_modeChosen = false;
        m_modeInUse = m_mode;
        m_remoteEpoch.reset();
        m_initializeId = NewId(L"a");
        m_send(Control::Initialize(m_initializeId));
    }

    void Session::Say(Message message)
    {
        AddSaid(message);
        m_suggested.clear();
        m_working = true;
        m_stopping = false;
        m_finishedTask.clear();
        m_saidSomething = false;
        m_failedAlready = false;
        if (m_ready) m_send(Control::UserMessage(message));
        else m_unsent.push_back(std::move(message));
    }

    void Session::Give(Message message)
    {
        if (!CanGive()) return Say(std::move(message));
        auto id = NewUuid();
        AddSaid(message);
        m_send(Control::UserMessage(message, id));
        m_given[id] = { std::move(message), m_items.back().Id };
    }

    /// One that has not been read is not in the conversation.
    void Session::TakeBack(std::wstring const& id)
    {
        auto given = m_given.find(id);
        if (given == m_given.end()) return;
        if (auto item = Find(given->second.ItemId))
        {
            item->Removed = true;
            Touch(item->Id);
        }
        m_unread.push_back(std::move(given->second.What));
        m_given.erase(given);
    }

    bool Session::Answer(std::wstring const& id, Value const& answer)
    {
        auto open = std::find_if(m_requests.begin(), m_requests.end(), [&](auto const& r) { return r.second.ItemId == id; });
        auto item = Find(id);
        if (open == m_requests.end() || !item) return false;

        auto choice = TextOf(answer, L"choice"), text = TextOf(answer, L"text");
        auto response = Value::MakeObject();
        auto kept = Value::MakeObject();
        kept.Set(L"choice", choice);
        if (!text.empty()) kept.Set(L"text", text);
        auto state = State::Done;

        auto deny = [&](std::wstring const& message)
        {
            response.Set(L"behavior", L"deny");
            response.Set(L"message", message);
            state = State::Denied;
        };
        auto allow = [&](Value input)
        {
            response.Set(L"behavior", L"allow");
            response.Set(L"updatedInput", std::move(input));
        };

        if (item->Name == L"AskUserQuestion")
        {
            auto input = item->Input;
            auto answers = Value::MakeObject();
            auto own = TextOf(answer, L"response");
            auto given = answer.Find(L"answers");
            auto questions = input.Find(L"questions");
            if (!own.empty())
            {
                input.Set(L"response", own);
                kept.Set(L"response", own);
            }
            else
            {
                if (!given || !questions || given->Items().size() != questions->Items().size()) return false;
                for (size_t i = 0; i < given->Items().size(); ++i)
                {
                    std::wstring words;
                    if (auto chosen = given->Items()[i].Find(L"chosen"))
                        for (auto const& label : chosen->Items()) words += (words.empty() ? L"" : L", ") + label.AsString().value_or(L"");
                    if (auto other = TextOf(given->Items()[i], L"other"); !other.empty()) words += (words.empty() ? L"" : L", ") + other;
                    if (words.empty()) return false;
                    answers.Set(TextOf(questions->Items()[i], L"question"), words);
                }
            }
            input.Set(L"answers", answers);
            kept.Set(L"answers", answers);
            allow(std::move(input));
        }
        else if (item->Name == L"ExitPlanMode")
        {
            if (choice == L"keep") deny(text.empty() ? L"The user wants to keep planning. Ask what to change." : text);
            else if (choice == L"approve" || choice == L"edits")
            {
                allow(item->Input);
                auto mode = Value::MakeObject();
                mode.Set(L"type", L"setMode");
                mode.Set(L"mode", choice == L"edits" ? L"acceptEdits" : L"default");
                mode.Set(L"destination", L"session");
                auto updates = Value::MakeArray();
                updates.Append(mode);
                response.Set(L"updatedPermissions", updates);
            }
            else return false;
        }
        else if (item->Name == L"elicitation")
        {
            if (choice == L"decline")
            {
                response.Set(L"action", L"decline");
                state = State::Denied;
            }
            else if (choice == L"accept")
            {
                response.Set(L"action", L"accept");
                if (TextOf(item->Input, L"mode") != L"url")
                {
                    auto content = Chat::Form::Read(item->Input).Take(answer);
                    if (!content) return false;
                    kept.Set(L"content", *content);
                    response.Set(L"content", std::move(*content));
                }
            }
            else return false;
        }
        else if (choice == L"deny") deny(text.empty() ? L"The user denied this." : text);
        else if (choice == L"allow" || choice == L"always")
        {
            allow(item->Input);
            if (choice == L"always")
            {
                auto suggestions = item->Details.Find(L"permission_suggestions");
                if (!suggestions || suggestions->Items().empty()) return false;
                response.Set(L"updatedPermissions", *suggestions);
            }
        }
        else return false;

        m_send(Control::Reply(open->second.RequestId, std::move(response)));
        item->Output = std::move(kept);
        Finish(*item, state);
        m_requests.erase(open);
        return true;
    }

    void Session::Stop()
    {
        if (!m_working) return;
        m_stopping = true;
        // Said before the process was ready, so never sent.
        if (!m_unsent.empty())
        {
            m_unsent.clear();
            Notice(L"stopped");
            EndTurn(State::Stopped);
            return;
        }
        // Otherwise Claude Code goes on with those when it has stopped.
        for (auto const& [id, given] : m_given)
        {
            auto request = Subtype(L"cancel_async_message");
            request.Set(L"message_uuid", id);
            m_asked[Send(std::move(request))] = L"unread:" + id;
        }
        Send(Subtype(L"interrupt"));
    }

    void Session::StopTask(std::wstring const& id)
    {
        auto item = Find(id);
        if (!item || item->Kind != Kind::Task || item->State != State::Running) return;
        auto request = Subtype(L"stop_task");
        request.Set(L"task_id", TextOf(item->Input, L"task_id"));
        Send(std::move(request));
    }

    void Session::AskForOutput()
    {
        if (!m_ready) return;
        for (auto const& item : m_items)
        {
            if (item.Kind != Kind::Task || item.State != State::Running) continue;
            if (std::any_of(m_asked.begin(), m_asked.end(), [&](auto const& a) { return a.second == item.Id; })) continue;
            auto request = Subtype(L"get_task_output");
            request.Set(L"task_id", TextOf(item.Input, L"task_id"));
            m_asked[Send(std::move(request))] = item.Id;
        }
    }

    void Session::SetModel(std::wstring const& model)
    {
        m_model = model;
        m_modelChosen = true;
        // A level the new model does not have gives way to its own.
        for (auto const& known : m_about.Models)
            if (known.Value == model && !m_effort.empty() &&
                std::find(known.Efforts.begin(), known.Efforts.end(), m_effort) == known.Efforts.end())
            {
                m_effort.clear();
                m_effortChosen = true;
            }
        // Another model has another cache, and maybe other room.
        for (auto const& known : m_about.Models)
            if (known.Value == model && known.Resolved != m_context.Model)
            {
                m_context.Forget();
                m_context.Model = known.Resolved;
            }
        m_effortInUse = m_effort;
        SendChoices();
    }

    void Session::SetEffort(std::wstring const& effort)
    {
        m_effort = m_effortInUse = effort;
        m_effortChosen = true;
        SendChoices();
    }

    void Session::SendChoices()
    {
        if (!m_ready) return;
        if (std::exchange(m_modeChosen, false))
        {
            auto request = Subtype(L"set_permission_mode");
            request.Set(L"mode", m_mode);
            m_asked[Send(std::move(request))] = L"mode";
        }
        if (m_working) return;
        bool changed = m_modelChosen || m_effortChosen;
        if (std::exchange(m_modelChosen, false))
        {
            auto request = Subtype(L"set_model");
            request.Set(L"model", m_model);
            Send(std::move(request));
        }
        if (std::exchange(m_effortChosen, false)) Send(Control::SetEffort(m_effort));
        // Only it knows what a model does when nothing is chosen.
        if (changed) m_asked[Send(Subtype(L"get_settings"))] = L"settings";
    }

    void Session::SetMode(std::wstring const& mode)
    {
        m_mode = mode;
        m_modeChosen = true;
        SendChoices();
    }

    void Session::TakeMode(std::wstring const& mode)
    {
        if (mode.empty()) return;
        m_modeInUse = mode;
        // Another has been chosen since.
        if (m_modeChosen || std::any_of(m_asked.begin(), m_asked.end(), [](auto const& each) { return each.second == L"mode"; })) return;
        m_mode = mode;
    }

    void Session::SetRemote(bool on, std::wstring const& name)
    {
        using State = Agents::Remote::State;
        m_remoteName = name;
        if (on == (m_remote.Is != State::Off)) return;
        if (!m_ready)
        {
            m_remoteWanted = on;
            m_remote.Is = on ? State::Connecting : State::Off;
        }
        else AskRemote(on);
    }

    void Session::AskRemote(bool on)
    {
        using State = Agents::Remote::State;
        m_remoteWanted = false;
        if (on && !m_about.RemoteAvailable)
        {
            m_remote = {};
            m_remote.Refused = true;
            Notice(L"remoteNotOffered");
            return;
        }
        auto request = Subtype(L"remote_control");
        request.Set(L"enabled", on);
        if (on && !m_remoteName.empty()) request.Set(L"name", m_remoteName);
        m_remote.Is = on ? State::Connecting : State::Off;
        m_remote.Url.clear();
        m_asked[Send(std::move(request))] = on ? L"remote" : L"remoteOff";
    }

    void Session::OnRemote(Value const& outer)
    {
        using State = Agents::Remote::State;
        // Turned off again meanwhile.
        if (m_remote.Is != State::Connecting) return;
        auto answer = outer.Find(L"response");
        auto url = answer ? TextOf(*answer, L"session_url") : L"";
        // It is opened and copied as it is.
        if (TextOf(outer, L"subtype") != L"success" || !url.starts_with(L"https://"))
        {
            m_remote = {};
            Notice(L"remoteFailed", TextOf(outer, L"error"));
            return;
        }
        m_remote = { State::On, url };
        auto epoch = answer->Find(L"bridge_epoch");
        m_remoteEpoch = epoch ? epoch->AsNumber() : std::nullopt;
    }

    /// It goes up and down by itself too: turned off from the phone, or for
    /// all sessions in Claude Code.
    void Session::OnBridge(Value const& message)
    {
        using State = Agents::Remote::State;
        auto epoch = message.Find(L"bridge_epoch");
        auto of = epoch ? epoch->AsNumber() : std::nullopt;
        if (of && m_remoteEpoch && *of != *m_remoteEpoch) return;
        auto state = TextOf(message, L"state");
        if (state == L"connected")
        {
            m_remote.Is = State::On;
            if (of) m_remoteEpoch = of;
        }
        else if ((state == L"failed" || state == L"policy_disabled") && m_remote.Is == State::On)
        {
            m_remote = {};
            m_remote.Refused = state == L"policy_disabled";
            // Ended there by the user, who knows.
            if (TextOf(message, L"failure_kind") != L"ended_elsewhere") Notice(L"remoteLost");
        }
    }

    // --------------------------------------------------------- from a file

    void Session::Replay(Value const& record, long long at)
    {
        if (Json::IsSet(record, L"isSidechain")) return;
        auto type = TextOf(record, L"type");
        m_replayed = Time::Parse(TextOf(record, L"timestamp"));
        if (!m_replayed) m_replayed = 1;
        m_run = L"@" + std::to_wstring(at) + L".";
        m_numbered = 0;
        bool was = m_seemsAtWork;
        auto had = m_items.size();

        if (type == L"assistant")
        {
            OnAssistant(record);
            ReplayAsking(record);
            auto inner = record.Find(L"message");
            auto why = inner ? TextOf(*inner, L"stop_reason") : std::wstring();
            m_seemsAtWork = TextOf(record, L"error").empty() && (why.empty() || why == L"tool_use" || why == L"pause_turn");
        }
        else if (type == L"user") ReplayUser(record);
        else if (type == L"attachment")
        {
            // Written while a turn was running, and given to it on the way.
            auto attached = record.Find(L"attachment");
            auto origin = attached ? attached->Find(L"origin") : nullptr;
            if (origin && TextOf(*attached, L"type") == L"queued_command" && TextOf(*origin, L"kind") == L"task-notification") ReplayTaskEnd(TextOf(*attached, L"prompt"));
            else if (origin && TextOf(*attached, L"type") == L"queued_command" && TextOf(*origin, L"kind") == L"human")
            {
                auto inner = Value::MakeObject();
                if (auto prompt = attached->Find(L"prompt")) inner.Set(L"content", *prompt);
                auto written = Value::MakeObject();
                written.Set(L"message", inner);
                ReplayUser(written);
            }
        }
        else if (type == L"system" && TextOf(record, L"subtype") == L"compact_boundary") OnSystem(record);
        m_working = false;
        // What the user writes begins a turn, whatever became of the last one.
        bool begins = type == L"user" && m_items.size() > had && m_items.back().Kind == Kind::User;
        if (m_seemsAtWork && (!was || begins))
            m_atWorkSince = type == L"user" && m_replayed > 1 ? m_replayed : 0;
        if (m_replayed > 1) m_before = m_replayed;
        m_replayed = 0;
    }

    void Session::ReplayStep(Value const& record, long long at, std::wstring const& call)
    {
        auto type = TextOf(record, L"type");
        m_replayed = Time::Parse(TextOf(record, L"timestamp"));
        if (!m_replayed) m_replayed = 1;
        // Its places are in another file than the conversation's.
        m_run = L"@" + call + L"." + std::to_wstring(at) + L".";
        m_numbered = 0;
        auto had = m_items.size();
        if (type == L"assistant")
        {
            auto step = record;
            step.Set(L"parent_tool_use_id", call);
            OnAssistant(step);
        }
        else if (type == L"user")
        {
            // Its other text is the task it was given, which the call has.
            auto inner = record.Find(L"message");
            if (auto content = inner ? inner->Find(L"content") : nullptr)
                for (auto const& block : content->Items())
                    if (TextOf(block, L"type") == L"tool_result") OnToolResult(block, record);
        }
        // An error of the service's is not the conversation's either.
        for (auto i = had; i < m_items.size(); ++i) m_items[i].Parent = call;
        m_working = false;
        m_replayed = 0;
    }

    /// Word of a background task that ended, which Claude Code gives the agent.
    void Session::ReplayTaskEnd(std::wstring_view text)
    {
        auto inside = [&](std::wstring_view from, std::wstring_view to)
        {
            auto at = text.find(from);
            auto end = at == text.npos ? at : text.find(to, at + from.size());
            return end == text.npos ? std::wstring() : std::wstring(text.substr(at + from.size(), end - at - from.size()));
        };
        auto name = inside(L"<summary>", L"</summary>");
        // Its name is what stands in quotes: Background command "Build it" completed.
        if (auto first = name.find(L'"'), last = name.rfind(L'"'); first != name.npos && last > first + 1) name = name.substr(first + 1, last - first - 1);
        name = Chat::WithoutNotes(name);
        if (name.empty()) return;
        auto status = inside(L"<status>", L"</status>");
        Item item;
        item.Id = NewId(L"b");
        item.Kind = Kind::Task;
        item.Name = std::move(name);
        Finish(Add(std::move(item)), status == L"failed" ? State::Failed : status == L"stopped" || status == L"killed" ? State::Stopped : State::Done);
    }

    void Session::ReplayUser(Value const& record)
    {
        auto inner = record.Find(L"message");
        auto content = inner ? inner->Find(L"content") : nullptr;
        if (!content) return;
        std::wstring text = content->AsString().value_or(L"");
        std::vector<std::wstring> images;
        for (auto const& block : content->Items())
        {
            auto type = TextOf(block, L"type");
            if (type == L"tool_result")
            {
                if (auto call = Find(TextOf(block, L"tool_use_id")); call && (call->Name == L"AskUserQuestion" || call->Name == L"ExitPlanMode"))
                    ReplayAnswer(*call, block, record);
                else OnToolResult(block, record);
            }
            else if (type == L"text") text += (text.empty() ? L"" : L"\n") + TextOf(block, L"text");
            else if (type == L"image")
                if (auto source = block.Find(L"source"); source && TextOf(*source, L"media_type").starts_with(L"image/"))
                    images.push_back(L"data:" + TextOf(*source, L"media_type") + L";base64," + TextOf(*source, L"data"));
        }
        // Claude Code's own: a skill's text, the summary of what was before,
        // word of a task that ended.
        if (Json::IsSet(record, L"isMeta") || Json::IsSet(record, L"isCompactSummary")) return;
        // Its own commands, such as /compact, are not for the agent.
        m_seemsAtWork = !text.starts_with(L"<command-") && !text.starts_with(L"<local-command");
        if (auto origin = record.Find(L"origin"); origin && !TextOf(*origin, L"kind").empty() && TextOf(*origin, L"kind") != L"human")
        {
            if (TextOf(*origin, L"kind") == L"task-notification") ReplayTaskEnd(text);
            return;
        }
        if (text.starts_with(L"[Request interrupted by user"))
        {
            m_seemsAtWork = false;
            for (auto& item : m_items)
                if (item.State == State::Running) Finish(item, State::Stopped);
            Notice(L"stopped");
            return;
        }
        // "/compact" is kept in tags, and is what the user wrote.
        if (auto from = text.find(L"<command-name>"); from != std::wstring::npos)
        {
            from += 14;
            auto name = text.substr(from, text.find(L'<', from) - from);
            auto more = text.find(L"<command-args>");
            if (more != std::wstring::npos)
                if (auto arguments = text.substr(more + 14, text.find(L"</command-args>", more) - more - 14); !arguments.empty()) name += L" " + arguments;
            text = name;
        }
        text = Chat::WithoutNotes(text);
        auto files = TakeFiles(text);
        auto start = text.find_first_not_of(L" \t\r\n");
        if (start == std::wstring::npos && images.empty() && files.empty()) return;
        // Whatever has no answer by now never got one.
        for (auto& item : m_items)
            if (item.State == State::Running) Finish(item, State::Stopped);
        Item item;
        item.Id = NewId(L"u");
        item.Kind = Kind::User;
        item.Text = start == std::wstring::npos ? L"" : text.substr(start, text.find_last_not_of(L" \t\r\n") - start + 1);
        item.Images = std::move(images);
        if (!files.empty())
        {
            item.Details = Value::MakeObject();
            item.Details.Set(L"files", Message::ToJson(files));
        }
        Add(std::move(item));
    }

    bool Session::SeemsToWait() const
    {
        return std::any_of(m_items.begin(), m_items.end(), [](Item const& item) { return item.Kind == Kind::Request && item.State == State::Running; });
    }

    /// A question or a plan that another program shows. It is running and not
    /// open: only there can it be answered.
    void Session::ReplayAsking(Value const& record)
    {
        auto inner = record.Find(L"message");
        auto content = inner ? inner->Find(L"content") : nullptr;
        if (!content) return;
        for (auto const& block : content->Items())
        {
            auto name = TextOf(block, L"name");
            if (TextOf(block, L"type") != L"tool_use" || (name != L"AskUserQuestion" && name != L"ExitPlanMode")) continue;
            auto call = Find(TextOf(block, L"id"));
            if (!call) continue;
            Item item;
            item.Id = L"request:" + call->Id;
            item.Kind = Kind::Request;
            item.Name = call->Name;
            item.Input = call->Input;
            item.State = State::Running;
            if (!Find(item.Id)) Add(std::move(item));
        }
    }

    /// The answer to one, which had a card of its own when it was live.
    void Session::ReplayAnswer(Item& call, Value const& block, Value const& record)
    {
        auto asked = Find(L"request:" + call.Id);
        Item made;
        made.Id = L"request:" + call.Id;
        made.Kind = Kind::Request;
        made.Name = call.Name;
        made.Input = call.Input;
        auto& item = asked ? *asked : made;
        item.Output = Value::MakeObject();
        bool denied = Json::IsSet(block, L"is_error");
        auto state = denied ? State::Denied : State::Done;
        if (auto result = record.Find(L"toolUseResult"))
            for (auto name : { L"answers", L"response" })
                if (auto value = result->Find(name)) item.Output.Set(name, *value);
        if (call.Name == L"ExitPlanMode") item.Output.Set(L"choice", denied ? L"keep" : L"approve");
        else if (denied) state = State::Withdrawn;
        Finish(call, State::Done);
        if (asked) return Finish(item, state);
        item.State = state;
        Add(std::move(made));
    }

    // ----------------------------------------------------- from Claude Code

    void Session::Receive(std::string_view line)
    {
        auto parsed = Json::Parse(Json::FromUtf8(line));
        // Not one of its messages: a warning printed by something it ran.
        if (!parsed || parsed->GetKind() != Value::Kind::Object) return;
        auto const& message = *parsed;
        auto type = TextOf(message, L"type");

        if (type == L"stream_event") OnStream(message);
        else if (type == L"assistant") OnAssistant(message);
        else if (type == L"user") OnUser(message);
        else if (type == L"system") OnSystem(message);
        else if (type == L"result") OnResult(message);
        else if (type == L"control_request") OnRequest(message);
        else if (type == L"control_response") OnResponse(message);
        else if (type == L"control_cancel_request")
        {
            auto id = TextOf(message, L"request_id");
            auto open = m_requests.find(id);
            if (auto item = open != m_requests.end() && m_remote.Is == Agents::Remote::State::On ? Find(open->second.ItemId) : nullptr)
            {
                item->Output = Value::MakeObject();
                item->Output.Set(L"choice", L"elsewhere");
            }
            Withdraw(id, State::Withdrawn);
        }
        else if (type == L"rate_limit_event")
        {
            auto info = message.Find(L"rate_limit_info");
            if (info) m_limits = Control::LimitsIn(*info);
            if (info && TextOf(*info, L"status") == L"rejected" && !Json::IsSet(*info, L"isUsingOverage"))
                Notice(L"limit", {}, *info, State::Failed);
        }
        else if (type == L"auth_status")
        {
            if (auto error = TextOf(message, L"error"); !error.empty()) Notice(L"signIn", error, {}, State::Failed);
        }
        else if (type == L"conversation_reset") Notice(L"cleared");
        else if (type == L"prompt_suggestion")
        {
            auto text = TextOf(message, L"suggestion");
            std::replace_if(text.begin(), text.end(), [](wchar_t c) { return c == L'\n' || c == L'\r' || c == L'\t'; }, L' ');
            Core::TrimEnd(text);
            // Longer than this it is no suggestion, and would not fit the box.
            m_suggested = text.size() <= 300 ? Chat::Visible(text) : std::wstring();
        }
        else if (type == L"command_lifecycle")
        {
            // What was given is being read. Too late for the turn: then it
            // has one of its own, which begins here.
            if (TextOf(message, L"state") == L"started" && m_given.erase(TextOf(message, L"command_uuid"))) m_working = true;
        }
        else Unknown(type, message);
    }

    void Session::Unknown(std::wstring const& type, Value const& message)
    {
        if (!IsSilent(type)) Other(type, message);
    }

    void Session::OnStream(Value const& message)
    {
        auto event = message.Find(L"event");
        if (!event || !TextOf(message, L"parent_tool_use_id").empty()) return;
        auto type = TextOf(*event, L"type");
        m_working = true;
        m_suggested.clear();

        if (type == L"message_start")
        {
            auto started = event->Find(L"message");
            m_message = started ? TextOf(*started, L"id") : L"";
            m_writing = 0;
            m_blocks.clear();
            if (started)
            {
                m_context.Model = TextOf(*started, L"model");
                if (auto usage = started->Find(L"usage")) m_context.Take(*usage, m_now());
            }
            return;
        }
        if (type == L"message_delta")
        {
            if (auto usage = event->Find(L"usage"))
            {
                m_context.Take(*usage, m_now());
                m_writing = 0;
            }
            return;
        }
        // About four letters each, until the service has counted. Thoughts it
        // tells of itself (thinking_tokens).
        if (type == L"content_block_delta")
            if (auto delta = event->Find(L"delta")) m_writing += (TextOf(*delta, L"text").size() + TextOf(*delta, L"partial_json").size()) / 4.0;

        auto index = event->Find(L"index");
        auto at = static_cast<size_t>((std::max)(0, index ? index->AsInt().value_or(0) : 0));

        if (type == L"content_block_start")
        {
            auto block = event->Find(L"content_block");
            if (!block || at > 10'000) return;
            if (m_blocks.size() <= at) m_blocks.resize(at + 1);
            auto kind = TextOf(*block, L"type");
            Item item;
            item.Id = m_message + L":" + std::to_wstring(at);
            item.State = State::Running;
            if (kind == L"text")
            {
                item.Kind = Kind::Answer;
                item.Text = TextOf(*block, L"text");
            }
            else if (kind == L"thinking" || kind == L"redacted_thinking") item.Kind = Kind::Thinking;
            else if (kind == L"tool_use")
            {
                // Its input comes in pieces and is shown when it is whole; the
                // line says meanwhile what is on its way.
                item.Kind = Kind::Activity;
                item.Id = TextOf(*block, L"id");
                item.Name = TextOf(*block, L"name");
                if (Chat::IsHidden(item.Name)) return;
            }
            else return;
            m_blocks[at] = { item.Id, item.Kind };
            Add(std::move(item));
            return;
        }

        if (at >= m_blocks.size() || m_blocks[at].ItemId.empty()) return;
        auto item = Find(m_blocks[at].ItemId);
        if (!item) return;

        if (type == L"content_block_delta")
        {
            auto delta = event->Find(L"delta");
            if (!delta || m_blocks[at].Finished) return;
            auto kind = TextOf(*delta, L"type");
            auto more = kind == L"text_delta" ? TextOf(*delta, L"text") : kind == L"thinking_delta" ? TextOf(*delta, L"thinking") : L"";
            if (more.empty()) return;
            item->Text += more;
            m_saidSomething = m_saidSomething || item->Kind == Kind::Answer;
            Touch(item->Id);
        }
        else if (type == L"content_block_stop" && item->Kind != Kind::Activity && item->State == State::Running)
            Finish(*item, State::Done);
    }

    void Session::OnAssistant(Value const& message)
    {
        auto inner = message.Find(L"message");
        auto content = inner ? inner->Find(L"content") : nullptr;
        if (!content) return;
        auto parent = TextOf(message, L"parent_tool_use_id");
        auto uuid = TextOf(message, L"uuid");
        if (parent.empty()) m_working = true;

        if (auto superseded = message.Find(L"supersedes"))
            for (auto const& old : superseded->Items())
                for (auto const& id : m_byMessage[old.AsString().value_or(L"")])
                    if (auto item = Find(id))
                    {
                        item->Removed = true;
                        Touch(id);
                    }

        // The service's errors come as if the assistant had said them.
        if (auto error = TextOf(message, L"error"); !error.empty())
        {
            std::wstring words;
            for (auto const& block : content->Items()) words += TextOf(block, L"text");
            bool signIn = error == L"authentication_failed" || error == L"oauth_org_not_allowed";
            m_failedAlready = true;
            Notice(signIn ? L"signIn" : error == L"rate_limit" ? L"limit" : L"failed", words, {}, State::Failed);
            return;
        }

        if (auto usage = inner->Find(L"usage"); usage && m_replayed && parent.empty())
        {
            m_context.Model = TextOf(*inner, L"model");
            m_context.Take(*usage, m_replayed);
        }

        auto id = TextOf(*inner, L"id");
        for (auto const& block : content->Items())
        {
            auto type = TextOf(block, L"type");
            if (type == L"tool_use" || type == L"server_tool_use" || type == L"mcp_tool_use")
            {
                OnToolCall(block, parent);
                if (!uuid.empty()) m_byMessage[uuid].push_back(TextOf(block, L"id"));
                continue;
            }
            auto kind = type == L"text" ? Kind::Answer : Kind::Thinking;
            if (type != L"text" && type != L"thinking" && type != L"redacted_thinking") continue;
            auto text = TextOf(block, type == L"text" ? L"text" : L"thinking");

            // Already here, if it was streamed: this is the whole of it.
            Item* item = nullptr;
            if (parent.empty() && id == m_message)
                for (auto& streamed : m_blocks)
                    if (streamed.Kind == kind && !streamed.Finished && !streamed.ItemId.empty())
                    {
                        streamed.Finished = true;
                        item = Find(streamed.ItemId);
                        break;
                    }
            if (!item)
            {
                // In a file a thought without words still says how long it took.
                bool timed = kind == Kind::Thinking && m_replayed > 1 && m_before && parent.empty();
                if (text.empty() && !timed) continue;
                Item made;
                made.Id = NewId(L"m");
                made.Parent = parent;
                made.Kind = kind;
                if (timed)
                {
                    // The file has the time it took; without it, since what was before.
                    auto took = message.Find(L"thinkingDurationMs");
                    made.Started = took && took->AsNumber() ? m_replayed - *took->AsNumber() : m_before;
                }
                item = &Add(std::move(made));
            }
            if (!text.empty()) item->Text = text;
            Finish(*item, State::Done);
            if (kind == Kind::Answer && parent.empty()) m_saidSomething = true;
            if (!uuid.empty()) m_byMessage[uuid].push_back(item->Id);
        }
    }

    void Session::OnToolCall(Value const& block, std::wstring const& parent)
    {
        auto name = TextOf(block, L"name");
        auto input = block.Find(L"input");
        if (name == L"TodoWrite" || name == L"TaskUpdate") UpdateTodo(name, TextOf(block, L"id"), input ? *input : Value{}, {});
        Item item;
        item.Id = TextOf(block, L"id");
        if (auto existing = Find(item.Id)) item = *existing;
        item.Parent = parent;
        item.Kind = Kind::Activity;
        item.State = State::Running;
        item.Name = name;
        if (input) item.Input = *input;
        if (Chat::IsHidden(name))
        {
            // Kept for its result, not shown.
            item.Removed = true;
        }
        Add(std::move(item));
    }

    void Session::OnUser(Value const& message)
    {
        auto inner = message.Find(L"message");
        auto content = inner ? inner->Find(L"content") : nullptr;
        if (!content) return;
        // Text here is Claude Code's own: a sub-agent's task, "interrupted",
        // the answer to a command of ours. What the user writes is in the
        // conversation already.
        for (auto const& block : content->Items())
            if (TextOf(block, L"type") == L"tool_result") OnToolResult(block, message);
        // Unless it was written on the phone.
        if (m_remote.Is != Agents::Remote::State::On || !TextOf(message, L"parent_tool_use_id").empty() ||
            Json::IsSet(message, L"isSynthetic") || Json::IsSet(message, L"isMeta")) return;
        if (auto origin = message.Find(L"origin"); origin && !TextOf(*origin, L"kind").empty() && TextOf(*origin, L"kind") != L"human") return;
        std::wstring words = content->AsString().value_or(L"");
        for (auto const& block : content->Items())
            if (TextOf(block, L"type") == L"text") words += (words.empty() ? L"" : L"\n") + TextOf(block, L"text");
        words = Chat::WithoutNotes(words);
        if (words.find_first_not_of(L" \t\r\n") == std::wstring::npos || words.starts_with(L"[Request interrupted") || words.starts_with(L"<")) return;
        if (m_working && !m_items.empty() && m_items.back().Kind == Kind::User && m_items.back().Text == words) return;
        AddSaid(Message(words));
        m_working = true;
    }

    void Session::OnToolResult(Value const& block, Value const& message)
    {
        auto item = Find(TextOf(block, L"tool_use_id"));
        if (!item) return;

        std::wstring text;
        if (auto content = block.Find(L"content"))
        {
            if (auto plain = content->AsString()) text = *plain;
            for (auto const& part : content->Items())
            {
                auto type = TextOf(part, L"type");
                if (type == L"text") text += (text.empty() ? L"" : L"\n") + TextOf(part, L"text");
                if (type != L"image") continue;
                auto source = part.Find(L"source");
                if (!source || TextOf(*source, L"type") != L"base64") continue;
                auto media = TextOf(*source, L"media_type");
                if (media.starts_with(L"image/")) item->Images.push_back(L"data:" + media + L";base64," + TextOf(*source, L"data"));
            }
        }
        Cut(text);
        item->Text = std::move(text);
        auto result = message.Find(L"tool_use_result");
        if (!result) result = message.Find(L"toolUseResult");
        if (result) item->Output = Kept(*result);

        auto state = State::Done;
        if (Json::IsSet(block, L"is_error"))
        {
            state = m_stopping ? State::Stopped : State::Failed;
            if (auto about = message.Find(L"tool_result_meta"))
                for (auto const& entry : about->Items())
                    if (TextOf(entry, L"id") == item->Id && !TextOf(entry, L"non_execution_kind").empty() && !m_stopping)
                        state = State::Denied;
            if (!TextOf(message, L"toolDenialKind").empty()) state = State::Denied;
        }
        Finish(*item, state);

        if (state == State::Done)
        {
            if (item->Name == L"ScheduleWakeup") m_wakeups.insert(L"wakeup");
            else if (item->Name == L"CronCreate") m_wakeups.insert(TextOf(item->Output, L"id"));
            else if (item->Name == L"CronDelete") m_wakeups.erase(TextOf(item->Input, L"id"));
        }

        // Last: it may add an item, and move this one.
        if (item->Name == L"TaskCreate" && result && state == State::Done)
        {
            auto input = item->Input;
            auto call = item->Id;
            UpdateTodo(L"TaskCreate", call, input, *result);
        }
    }

    void Session::UpdateTodo(std::wstring const& tool, std::wstring const& call, Value const& input, Value const& output)
    {
        auto existing = Find(Chat::TodoNow);
        auto list = existing ? existing->Input : Value::MakeArray();

        if (tool == L"TodoWrite")
        {
            auto todos = input.Find(L"todos");
            if (!todos) return;
            list = *todos;
        }
        else if (tool == L"TaskCreate")
        {
            auto made = output.Find(L"task");
            auto task = Value::MakeObject();
            task.Set(L"id", made ? TextOf(*made, L"id") : L"");
            task.Set(L"content", TextOf(input, L"subject"));
            task.Set(L"activeForm", TextOf(input, L"activeForm"));
            task.Set(L"status", L"pending");
            list.Append(task);
        }
        else
        {
            auto changed = Value::MakeArray();
            bool known = false;
            for (auto task : list.Items())
            {
                if (TextOf(task, L"id") == TextOf(input, L"taskId"))
                {
                    known = true;
                    auto status = TextOf(input, L"status");
                    if (status == L"deleted") continue;
                    if (!status.empty()) task.Set(L"status", status);
                    if (auto subject = TextOf(input, L"subject"); !subject.empty()) task.Set(L"content", subject);
                    if (auto active = TextOf(input, L"activeForm"); !active.empty()) task.Set(L"activeForm", active);
                }
                changed.Append(task);
            }
            // Made earlier in the file than what has been read of it.
            if (!known) return;
            list = changed;
        }
        KeepTodo(std::move(list), call);
    }

    void Session::OnSystem(Value const& message)
    {
        auto subtype = TextOf(message, L"subtype");

        if (subtype == L"init")
        {
            m_id = TextOf(message, L"session_id");
            TakeMode(TextOf(message, L"permissionMode"));
            if (m_model.empty()) m_model = L"default";
            if (!m_working) Continued();
            m_working = true;
            if (auto servers = message.Find(L"mcp_servers")) OnServers(*servers);
        }
        else if (subtype == L"bridge_state") OnBridge(message);
        else if (subtype == L"thinking_tokens")
        {
            auto more = message.Find(L"estimated_tokens_delta");
            if (more && TextOf(message, L"parent_tool_use_id").empty()) m_writing += more->AsNumber().value_or(0);
        }
        else if (subtype == L"commands_changed") m_commands = Control::CommandsIn(message);
        else if (subtype == L"status")
        {
            TakeMode(TextOf(message, L"permissionMode"));
            if (TextOf(message, L"status") == L"compacting")
            {
                Item item;
                item.Id = L"compacting";
                item.Name = L"compacting";
                item.State = State::Running;
                Add(std::move(item));
            }
            else if (auto item = Find(L"compacting"); item && !item->Removed)
            {
                item->Removed = true;
                Touch(item->Id);
            }
            if (TextOf(message, L"compact_result") == L"failed") Notice(L"compactFailed", TextOf(message, L"compact_error"), {}, State::Failed);
        }
        else if (subtype == L"compact_boundary")
        {
            Notice(L"compacted");
            m_context.Forget();
        }
        else if (subtype == L"api_retry")
        {
            // One line, counting up.
            auto last = m_items.empty() ? nullptr : &m_items.back();
            if (last && last->Name == L"retry")
            {
                last->Input = message;
                Touch(last->Id);
            }
            else Notice(L"retry", {}, message);
        }
        else if (subtype == L"informational" || subtype == L"local_command_output") Notice(L"says", TextOf(message, L"content"));
        else if (subtype == L"notification")
        {
            auto priority = TextOf(message, L"priority");
            if (priority == L"high" || priority == L"immediate") Notice(L"says", TextOf(message, L"text"));
        }
        else if (subtype == L"model_refusal_fallback") Notice(L"model", TextOf(message, L"content"), message);
        else if (subtype == L"model_refusal_no_fallback") Notice(L"refused", TextOf(message, L"content"), message, State::Failed);
        else if (subtype == L"permission_denied") Notice(L"denied", TextOf(message, L"message"), message);
        else if (subtype == L"hook_response")
        {
            if (TextOf(message, L"outcome") == L"error")
                Notice(L"hook", TextOf(message, TextOf(message, L"stderr").empty() ? L"output" : L"stderr"), {}, State::Failed);
        }
        else if (subtype == L"session_writes_lost") Notice(L"notSaved", {}, {}, State::Failed);
        else if (subtype.starts_with(L"task_")) OnTask(subtype, message);
        else Unknown(subtype, message);
    }

    void Session::OnServers(Value const& servers)
    {
        m_serversStart = false;
        std::map<std::wstring, std::wstring> now;
        for (auto const& server : servers.Items())
        {
            auto name = TextOf(server, L"name"), status = TextOf(server, L"status");
            m_serversStart = m_serversStart || status == L"pending";
            if (!name.empty() && (status == L"failed" || status == L"needs-auth")) now[name] = status;
        }
        for (auto [status, notice] : { std::pair{ L"failed", L"serverFailed" }, std::pair{ L"needs-auth", L"serverSignIn" } })
        {
            auto names = Value::MakeArray();
            std::wstring all;
            for (auto const& [name, is] : now)
                if (auto told = m_serversTold.find(name); is == status && (told == m_serversTold.end() || told->second != is))
                {
                    names.Append(name);
                    all += name + L"\n";
                }
            if (all.empty()) continue;
            // The same again, when the process is another one, is the same
            // line: it is not to come once for every time it starts.
            Item item;
            item.Id = std::wstring(notice) + L":" + all;
            item.Kind = Kind::Notice;
            item.Name = notice;
            item.Input = Value::MakeObject();
            item.Input.Set(L"servers", names);
            Add(std::move(item));
        }
        m_serversTold = std::move(now);
    }

    /// A turn that nobody asked for here.
    void Session::Continued()
    {
        auto why = Value::MakeObject();
        if (!m_finishedTask.empty()) why.Set(L"task", std::exchange(m_finishedTask, {}));
        else if (!m_wakeups.empty())
        {
            why.Set(L"scheduled", true);
            m_wakeups.erase(L"wakeup");
        }
        m_saidSomething = false;
        Notice(L"continued", {}, why);
        // Not something the turn has said: that is still to come.
        m_saidSomething = false;
    }

    void Session::OnTask(std::wstring const& subtype, Value const& message)
    {
        if (Json::IsSet(message, L"ambient")) return;
        auto id = L"task:" + TextOf(message, L"task_id");
        auto call = Find(TextOf(message, L"tool_use_id"));
        auto item = Find(id);

        auto show = [&](std::wstring name)
        {
            if (Find(id)) return;
            Item made;
            made.Id = id;
            made.Kind = Kind::Task;
            made.State = State::Running;
            made.Name = std::move(name);
            made.Input = Value::MakeObject();
            made.Input.Set(L"task_id", TextOf(message, L"task_id"));
            Add(std::move(made));
        };

        if (subtype == L"task_started")
        {
            // One in the foreground is its call's own line. Either way the call
            // knows its task, which the sub-agents' tag goes by.
            if (call)
            {
                if (call->Details.IsNull()) call->Details = Value::MakeObject();
                call->Details.Set(L"task", id);
                Touch(call->Id);
            }
            if (Json::IsSet(message, L"is_backgrounded")) show(TextOf(message, L"description"));
        }
        // A summary is progress in a sentence, and has no card of its own.
        else if (subtype == L"task_progress" || subtype == L"task_summary")
        {
            std::wstring doing;
            for (auto name : { L"summary", L"detail", L"description" })
                if (doing.empty()) doing = TextOf(message, name);
            if (call && !item && call->State == State::Running)
            {
                if (call->Details.IsNull()) call->Details = Value::MakeObject();
                call->Details.Set(L"progress", doing);
                Touch(call->Id);
            }
        }
        else if (subtype == L"task_updated")
        {
            auto patch = message.Find(L"patch");
            if (!patch) return;
            if (!item && Json::IsSet(*patch, L"is_backgrounded"))
            {
                // Sent to the background while it ran.
                auto owner = std::find_if(m_items.begin(), m_items.end(), [&](Item const& i) { return TextOf(i.Details, L"task") == id; });
                if (owner != m_items.end()) show(TextOf(owner->Input, L"description"));
                return;
            }
            auto status = TextOf(*patch, L"status");
            if (!item || item->State != State::Running) return;
            if (status == L"completed" || status == L"failed") m_finishedTask = item->Name;
            if (status == L"completed") Finish(*item, State::Done);
            else if (status == L"failed") Finish(*item, State::Failed);
            else if (status == L"killed") Finish(*item, State::Stopped);
        }
        else if (subtype == L"task_notification")
        {
            auto status = TextOf(message, L"status");
            if (!item) return;
            if (status != L"stopped") m_finishedTask = item->Name;
            // The last it wrote, which may have come since it was asked.
            auto request = Subtype(L"get_task_output");
            request.Set(L"task_id", TextOf(message, L"task_id"));
            m_asked[Send(std::move(request))] = item->Id;
            Finish(*item, status == L"failed" ? State::Failed : status == L"stopped" ? State::Stopped : State::Done);
        }
        else Unknown(subtype, message);
    }

    /// Whether a sub-agent asks, and not the main one.
    static bool IsSubAgents(Item const* request) { return request && (!request->Parent.empty() || !TextOf(request->Details, L"who").empty()); }

    void Session::EndTurn(State state, bool goesOn)
    {
        m_working = false;
        m_writing = 0;
        m_message.clear();
        m_blocks.clear();
        std::vector<std::wstring> over;
        for (auto const& [id, open] : m_requests)
            if (!goesOn || !IsSubAgents(Find(open.ItemId))) over.push_back(id);
        for (auto const& id : over) Withdraw(id, State::Withdrawn);
        for (auto& item : m_items)
            if (item.State == State::Running && item.Kind != Kind::Task) Finish(item, state);
        SendChoices();
    }

    void Session::OnResult(Value const& message)
    {
        auto reason = TextOf(message, L"terminal_reason");
        bool stopped = m_stopping || reason.starts_with(L"aborted");
        bool failed = Json::IsSet(message, L"is_error") && !stopped;
        auto said = TextOf(message, L"result");
        if (auto models = message.Find(L"modelUsage"))
            for (auto const& [model, use] : models->Members())
                if (auto room = use.Find(L"contextWindow"); room && room->AsNumber().value_or(0) > 0) m_rooms[model] = *room->AsNumber();

        if (stopped) Notice(L"stopped");
        else if (failed)
        {
            std::wstring words = said;
            if (auto errors = message.Find(L"errors"))
                for (auto const& error : errors->Items())
                {
                    auto text = error.AsString().value_or(L"");
                    // Notes from Claude Code to its makers.
                    if (!text.starts_with(L"[")) words += (words.empty() ? L"" : L"\n") + text;
                }
            if (!m_failedAlready) Notice(L"failed", words, {}, State::Failed);
        }
        else if (!m_saidSomething && !said.empty())
        {
            // A command of Claude Code's own, such as /context: its answer is
            // only here.
            Item item;
            item.Id = NewId(L"m");
            item.Kind = Kind::Answer;
            item.Text = Chat::WithoutNotes(said);
            Add(std::move(item));
        }
        m_stopping = false;
        m_failedAlready = false;
        m_saidSomething = false;
        // Those of the turn itself are done: what asks still is in the background.
        EndTurn(stopped || failed ? State::Stopped : State::Done, !stopped);
        // By now it is known how it went.
        if (std::exchange(m_serversStart, false)) m_asked[Send(Subtype(L"mcp_status"))] = L"servers";
    }

    void Session::OnRequest(Value const& message)
    {
        auto id = TextOf(message, L"request_id");
        auto request = message.Find(L"request");
        if (!request) return;
        auto subtype = TextOf(*request, L"subtype");

        Item item;
        item.Id = L"request:" + id;
        item.Kind = Kind::Request;
        item.State = State::Open;
        if (subtype == L"can_use_tool")
        {
            item.Name = TextOf(*request, L"tool_name");
            if (auto input = request->Find(L"input")) item.Input = *input;
            item.Details = Value::MakeObject();
            for (auto const& [name, value] : request->Members())
                if (name != L"input" && name != L"subtype") item.Details.Set(name, value);
            auto call = Find(TextOf(*request, L"tool_use_id"));
            if (auto agent = call && !call->Parent.empty() ? Find(call->Parent) : nullptr)
            {
                // Under its line, but when that is long past it would not be
                // seen there.
                if (agent->State == State::Running) item.Parent = agent->Id;
                else item.Details.Set(L"who", TextOf(agent->Input, L"description"));
            }
        }
        else if (subtype == L"elicitation")
        {
            item.Name = subtype;
            item.Input = *request;
        }
        else if (subtype == L"request_user_dialog")
        {
            // Only for programs that said they can show them, or another
            // device's to answer; an answer here would count as the user's.
            Unknown(subtype, *request);
            return;
        }
        else
        {
            m_send(Control::ReplyError(id, L"Not supported"));
            return;
        }
        // One in the background asks without there being a turn.
        if (TextOf(item.Details, L"who").empty()) m_working = true;
        m_requests[id] = { id, item.Id };
        Add(std::move(item));
    }

    void Session::Withdraw(std::wstring_view requestId, State state)
    {
        auto open = m_requests.find(std::wstring(requestId));
        if (open == m_requests.end()) return;
        if (auto item = Find(open->second.ItemId)) Finish(*item, state);
        m_requests.erase(open);
    }

    void Session::OnResponse(Value const& message)
    {
        auto outer = message.Find(L"response");
        if (!outer) return;
        auto id = TextOf(*outer, L"request_id");

        if (id == m_initializeId)
        {
            if (TextOf(*outer, L"subtype") != L"success")
            {
                m_broken = true;
                Notice(L"notStarted", TextOf(*outer, L"error"), {}, State::Failed);
                EndTurn(State::Stopped);
                return;
            }
            if (auto about = Control::ParseInitialized(Json::ToUtf8(Json::WriteCompact(message)), id)) m_about = *about;
            m_commands = m_about.Commands;
            if (m_mode.empty()) m_mode = m_about.PermissionMode;
            m_ready = true;
            // Before the first message, which they are for.
            bool working = std::exchange(m_working, false);
            m_modelChosen = m_modelChosen && !m_model.empty();
            bool told = m_modelChosen || m_effortChosen;
            SendChoices();
            if (!told) m_asked[Send(Subtype(L"get_settings"))] = L"settings";
            if (m_remoteWanted) AskRemote(true);
            m_working = working;
            while (!m_unsent.empty())
            {
                m_send(Control::UserMessage(m_unsent.front()));
                m_unsent.pop_front();
            }
            return;
        }

        auto asked = m_asked.find(id);
        if (asked == m_asked.end()) return;
        auto about = asked->second;
        m_asked.erase(asked);
        auto answer = outer->Find(L"response");
        if (about == L"remote") OnRemote(*outer);
        else if (about == L"remoteOff") return;
        else if (about == L"mode")
        {
            // What it is now, not what was asked for. Refused: as it was.
            auto mode = answer ? TextOf(*answer, L"mode") : L"";
            TakeMode(!mode.empty() ? mode : m_modeInUse.empty() ? L"default" : m_modeInUse);
        }
        else if (about.starts_with(L"unread:"))
        {
            if (answer && Json::IsSet(*answer, L"cancelled")) TakeBack(about.substr(7));
        }
        else if (about == L"servers")
        {
            if (auto servers = answer ? answer->Find(L"mcpServers") : nullptr) OnServers(*servers);
        }
        else if (about == L"settings")
        {
            if (answer && !m_effortChosen && !m_modelChosen) m_effortInUse = Control::EffortIn(*answer);
        }
        else if (auto item = Find(about); item && answer)
        {
            auto output = TextOf(*answer, L"output");
            if (output.empty() || output == item->Text) return;
            item->Text = output;
            Touch(item->Id);
        }
    }

    void Session::Ended(std::wstring_view errors)
    {
        bool wasReady = m_ready;
        bool interrupted = m_working && !m_stopping;
        m_ready = false;
        m_remote.Is = Agents::Remote::State::Off;
        m_remote.Url.clear();
        m_remoteWanted = false;
        m_unsent.clear();
        while (!m_given.empty()) TakeBack(m_given.begin()->first);
        if (interrupted || (!wasReady && !m_broken)) Notice(wasReady ? L"ended" : L"notStarted", std::wstring(errors), {}, State::Failed);
        auto lost = Value::MakeArray();
        for (auto& item : m_items)
            if (item.Kind == Kind::Task && item.State == State::Running)
            {
                lost.Append(item.Name);
                Finish(item, State::Stopped);
            }
        if (!lost.Items().empty() || !m_wakeups.empty())
        {
            auto input = Value::MakeObject();
            input.Set(L"tasks", lost);
            input.Set(L"scheduled", !m_wakeups.empty());
            m_wakeups.clear();
            Notice(L"lost", {}, input, State::Failed);
        }
        m_stopping = false;
        EndTurn(State::Stopped);
    }
}
