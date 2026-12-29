#include "Recording.h"
#include "Test.h"
#include "Agents/Agent.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

using namespace Agentur::Core;
using Json::TextOf;
using Json::Value;

namespace
{
    std::filesystem::path Root() { return REPO_ROOT; }

    std::string ReadAll(std::filesystem::path const& path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) Test::Fail(__FILE__, __LINE__, "cannot read " + path.string());
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    }

    std::map<std::wstring, std::wstring> const& Texts()
    {
        static auto const texts = []
        {
            std::map<std::wstring, std::wstring> table;
            auto csv = Json::FromUtf8(ReadAll(Root() / L"src/Agentur/Strings/strings.csv"));
            std::vector<std::wstring> row(1);
            bool quoted = false;
            for (size_t i = 0; i < csv.size(); ++i)
            {
                wchar_t c = csv[i];
                if (c == L'"' && quoted && i + 1 < csv.size() && csv[i + 1] == L'"') row.back() += csv[++i];
                else if (c == L'"') quoted = !quoted;
                else if (c == L',' && !quoted) row.emplace_back();
                else if (c == L'\n' && !quoted)
                {
                    if (row.size() > 1) table[row[0]] = row[1];
                    row.assign(1, L"");
                }
                else if (c != L'\r' || quoted) row.back() += c;
            }
            return table;
        }();
        return texts;
    }
}

namespace Recording
{
    std::vector<std::wstring> Names()
    {
        std::vector<std::wstring> names;
        for (auto const& agent : Agents::All())
            for (auto const& entry : std::filesystem::directory_iterator(Root() / L"tests/transcripts" / agent.Id))
                if (entry.path().extension() == L".jsonl") names.push_back(agent.Id + L"/" + entry.path().stem().wstring());
        return names;
    }

    std::unique_ptr<Agents::Session> SessionFor(std::wstring const& name, Agents::Session::Sender send)
    {
        return Agents::Of(name.substr(0, name.find(L'/'))).Make(std::move(send));
    }

    std::vector<Line> Load(std::wstring const& name)
    {
        std::vector<Line> lines;
        std::istringstream text(ReadAll(Root() / L"tests/transcripts" / ((name.find(L'/') == std::wstring::npos ? L"claude/" : L"") + name + L".jsonl")));
        for (std::string line; std::getline(text, line);)
        {
            auto parsed = Json::Parse(Json::FromUtf8(line));
            if (!parsed) Test::Fail(__FILE__, __LINE__, "a line that is not JSON");
            auto out = parsed->Find(L"out");
            lines.push_back({ out != nullptr, out ? *out : *parsed->Find(L"in") });
        }
        return lines;
    }

    namespace
    {
        /// The Agent Client Protocol, whose ids are numbers and whose
        /// requests go both ways.
        void PlayAcp(std::vector<Line> const& lines, Agents::Session& session, std::vector<std::string>& sent)
        {
            std::map<int, int> ids;
            auto idOf = [](Value const& message) { auto id = message.Find(L"id"); return id ? id->AsInt().value_or(-1) : -1; };
            session.SetFolder(L"C:\\Dev\\Demo");
            for (auto const& line : lines)
                if (TextOf(line.Message, L"method") == L"session/load") session.Load(TextOf(*line.Message.Find(L"params"), L"sessionId"), L"2.");
            for (auto const& line : lines)
            {
                auto method = TextOf(line.Message, L"method");
                auto params = line.Message.Find(L"params");
                if (line.FromAgent)
                {
                    auto message = line.Message;
                    if (method.empty())
                    {
                        auto known = ids.find(idOf(message));
                        if (known == ids.end()) continue;
                        message.Set(L"id", known->second);
                    }
                    session.Receive(Json::ToUtf8(Json::WriteCompact(message)));
                    continue;
                }
                if (method.empty())
                {
                    auto item = std::find_if(session.Items().begin(), session.Items().end(), [](auto const& i) { return i.State == Chat::State::Open; });
                    CHECK(item != session.Items().end());
                    auto result = line.Message.Find(L"result");
                    auto answer = Value::MakeObject();
                    // Copilot's id for it, and OpenCode's.
                    if (auto outcome = result->Find(L"outcome")) answer.Set(L"choice", TextOf(*outcome, L"optionId") == L"allow_once" || TextOf(*outcome, L"optionId") == L"once" ? L"allow" : L"deny");
                    else
                    {
                        answer.Set(L"choice", TextOf(*result, L"action"));
                        if (auto content = result->Find(L"content")) answer.Set(L"content", *content);
                    }
                    CHECK(session.Answer(std::wstring(item->Id), answer));
                    continue;
                }
                if (method == L"initialize") session.Start();
                else if (method == L"session/prompt") session.Say(TextOf(params->Find(L"prompt")->Items()[0], L"text"));
                else if (method == L"session/cancel") session.Stop();
                else if (method == L"session/set_config_option" && TextOf(*params, L"configId") == L"model") session.SetModel(TextOf(*params, L"value"));
                else if (method == L"session/set_config_option") session.SetMode(L"plan");
                for (auto each = sent.rbegin(); each != sent.rend(); ++each)
                    if (auto ours = Json::Parse(Json::FromUtf8(*each)); TextOf(*ours, L"method") == method)
                    {
                        ids[idOf(line.Message)] = idOf(*ours);
                        break;
                    }
            }
        }
    }

    void Play(std::vector<Line> const& lines, Agents::Session& session, std::vector<std::string>& sent)
    {
        if (!lines.empty() && lines[0].Message.Find(L"jsonrpc")) return PlayAcp(lines, session, sent);
        std::map<std::wstring, std::wstring> ids;
        for (auto const& line : lines)
        {
            auto type = TextOf(line.Message, L"type");
            if (line.FromAgent)
            {
                auto text = Json::ToUtf8(Json::WriteCompact(line.Message));
                if (type == L"control_response")
                {
                    // Our ids are numbered anew.
                    auto id = TextOf(*line.Message.Find(L"response"), L"request_id");
                    auto from = "\"request_id\":\"" + Json::ToUtf8(id) + "\"";
                    if (auto at = text.find(from); at != std::string::npos)
                        text.replace(at, from.size(), "\"request_id\":\"" + Json::ToUtf8(ids[id]) + "\"");
                }
                session.Receive(text);
                continue;
            }

            if (type == L"control_request")
            {
                auto request = line.Message.Find(L"request");
                if (TextOf(*request, L"subtype") == L"initialize") session.Start();
                else if (TextOf(*request, L"subtype") == L"interrupt") session.Stop();
                auto last = Json::Parse(Json::FromUtf8(sent.back()));
                ids[TextOf(line.Message, L"request_id")] = TextOf(*last, L"request_id");
            }
            else if (type == L"user") session.Say(TextOf(*line.Message.Find(L"message"), L"content"));
            else if (type == L"control_response")
            {
                auto outer = line.Message.Find(L"response");
                auto response = outer->Find(L"response");
                auto id = L"request:" + TextOf(*outer, L"request_id");
                auto item = std::find_if(session.Items().begin(), session.Items().end(), [&](auto const& i) { return i.Id == id; });
                CHECK(item != session.Items().end());
                bool denied = TextOf(*response, L"behavior") == L"deny";
                auto answer = Value::MakeObject();
                if (denied) answer.Set(L"text", TextOf(*response, L"message"));
                if (item->Name == L"ExitPlanMode") answer.Set(L"choice", denied ? L"keep" : L"approve");
                else if (item->Name == L"AskUserQuestion")
                {
                    auto list = Value::MakeArray();
                    for (auto const& [question, words] : response->Find(L"updatedInput")->Find(L"answers")->Members())
                    {
                        auto one = Value::MakeObject();
                        one.Set(L"other", words);
                        list.Append(one);
                    }
                    answer.Set(L"answers", list);
                }
                else answer.Set(L"choice", denied ? L"deny" : L"allow");
                CHECK(session.Answer(id, answer));
            }
        }
    }

    Chat::Setting English()
    {
        return { [](wchar_t const* key, std::initializer_list<std::wstring_view> values)
        {
            auto found = Texts().find(key);
            if (found == Texts().end()) Test::Fail(__FILE__, __LINE__, "no text for " + Test::Show(std::wstring(key)));
            auto text = found->second;
            // In one go: what is put in may itself hold a {1}.
            std::wstring out;
            for (size_t at = 0; at < text.size(); ++at)
            {
                size_t index = text[at] == L'{' && at + 2 < text.size() && text[at + 2] == L'}' ? static_cast<size_t>(text[at + 1] - L'0') : values.size();
                if (index < values.size())
                {
                    out += *(values.begin() + index);
                    at += 2;
                }
                else out += text[at];
            }
            return out;
        }, L"C:\\Dev\\Demo", Agents::Of(L"claude").Names };
    }
}
