// Plays a recording of an agent back over stdin and stdout, so the app can be
// run, tested and photographed without an account or a network:
//
//   FakeAgent.exe <recording.jsonl> [anything an agent is started with]
//
// It writes the recording's "out" lines, and at each "in" line waits for the
// app to send one of the same kind.
#include <windows.h>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <io.h>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include "Json.h"

using namespace Agentur::Core;
using Json::TextOf;
using Json::Value;

namespace
{
    /// What a line is, for telling whether the app sent the one expected.
    std::wstring KindOf(Value const& message)
    {
        // Copilot's (ACP): a request or a notification has a method, an answer
        // only the id of what it answers.
        if (message.Find(L"jsonrpc"))
        {
            auto method = TextOf(message, L"method");
            return method.empty() ? L"answer" : method;
        }
        auto kind = TextOf(message, L"type");
        if (auto request = message.Find(L"request")) kind += L"/" + TextOf(*request, L"subtype");
        return kind;
    }

    std::string IdOf(Value const& message)
    {
        auto id = message.Find(L"id");
        return id ? Json::ToUtf8(Json::WriteCompact(*id)) : std::string();
    }

    void Write(std::string line)
    {
        line += '\n';
        std::cout.write(line.data(), static_cast<std::streamsize>(line.size()));
        std::cout.flush();
    }

    void Replace(std::string& text, std::string const& from, std::string const& to)
    {
        for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    }
}

int wmain(int count, wchar_t** arguments)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    if (count < 2) return 2;
    std::ifstream recording(std::filesystem::path(arguments[1]), std::ios::binary);
    if (!recording) return 2;

    // The app numbers its requests its own way; the answers must carry its ids.
    std::map<std::string, std::string> ids;
    for (std::string text; std::getline(recording, text);)
    {
        auto line = Json::Parse(Json::FromUtf8(text));
        if (!line) return 3;
        if (auto out = line->Find(L"out"))
        {
            auto type = TextOf(*out, L"type");
            auto bytes = Json::ToUtf8(Json::WriteCompact(*out));
            if (type == L"control_response")
                for (auto const& [from, to] : ids) Replace(bytes, "\"request_id\":\"" + from + "\"", "\"request_id\":\"" + to + "\"");
            if (out->Find(L"jsonrpc") && TextOf(*out, L"method").empty())
                if (auto known = ids.find(IdOf(*out)); known != ids.end())
                {
                    auto answer = *out;
                    answer.Set(L"id", *Json::Parse(Json::FromUtf8(known->second)));
                    bytes = Json::ToUtf8(Json::WriteCompact(answer));
                }
            Write(bytes);
            bool brief = type == L"stream_event" || bytes.find("_chunk\"") != std::string::npos;
            std::this_thread::sleep_for(std::chrono::milliseconds(brief ? 20 : 60));
            continue;
        }

        auto expected = line->Find(L"in");
        for (;;)
        {
            std::string received;
            if (!std::getline(std::cin, received)) return 0;
            auto message = Json::Parse(Json::FromUtf8(received));
            if (!message) return 3;
            bool acp = message->Find(L"jsonrpc") != nullptr;
            auto id = acp ? IdOf(*message) : Json::ToUtf8(TextOf(*message, L"request_id"));
            if (KindOf(*message) == KindOf(*expected))
            {
                if (!id.empty()) ids[acp ? IdOf(*expected) : Json::ToUtf8(TextOf(*expected, L"request_id"))] = id;
                break;
            }
            if (acp)
            {
                if (!id.empty() && !TextOf(*message, L"method").empty())
                    Write("{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"result\":{\"sessions\":[]}}");
                continue;
            }
            // Something the recording has none of, such as a change of mode.
            if (!id.empty())
                Write("{\"type\":\"control_response\",\"response\":{\"subtype\":\"success\",\"request_id\":\"" + id + "\",\"response\":{}}}");
        }
    }
    for (std::string rest; std::getline(std::cin, rest);) {}
    return 0;
}
