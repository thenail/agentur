#include "Test.h"
#include "Others/Others.h"
#include <algorithm>
#include <thread>
#include "Todo/TodoServer.h"
#include <windows.h>
#include <filesystem>
#include <fstream>

using namespace Agentur::Core;
using Json::TextOf;
using Json::Value;
namespace fs = std::filesystem;

namespace
{
    struct Place
    {
        fs::path Folder;
        Place() : Folder(fs::temp_directory_path() / (L"agentur-others-" + std::to_wstring(GetCurrentProcessId()))) { fs::remove_all(Folder); fs::create_directories(Folder); }
        ~Place() { std::error_code e; fs::remove_all(Folder, e); }
        std::wstring Data() const { return Folder.wstring(); }
        void Work(std::vector<Others::Working> const& all) const
        {
            std::ofstream file(Others::StatePath(Data()), std::ios::binary | std::ios::trunc);
            file << Others::Write(all);
        }
    };

    Value Ask(Others::Server& server, std::string const& method, std::string const& params)
    {
        auto answer = server.Answer(R"({"jsonrpc":"2.0","id":3,"method":")" + method + R"(","params":)" + params + "}");
        CHECK(answer.has_value());
        CHECK(answer->find('\n') == std::string::npos);
        auto value = Json::Parse(Json::FromUtf8(*answer));
        CHECK(value && value->Find(L"id")->AsInt() == 3);
        return *value;
    }

    /// What the tool says, with "! " before it when it went wrong.
    std::wstring Call(Others::Server& server, std::string const& tool, std::string const& arguments)
    {
        auto result = *Ask(server, "tools/call", R"({"name":")" + tool + R"(","arguments":)" + arguments + "}").Find(L"result");
        return (Json::IsSet(result, L"isError") ? L"! " : L"") + TextOf(result.Find(L"content")->Items().at(0), L"text");
    }

    bool Has(std::wstring const& text, std::wstring const& part) { return text.find(part) != std::wstring::npos; }
}

TEST(Others_WhoWorksWhereIsWrittenAndRead)
{
    Place place;
    std::vector<Others::Working> all{ { L"c1", L"Logo \"redesign\"", L"Claude", L"C:\\Dev\\Agentur", L"working", { L"brand\\mark.svg", L"site\\static\\favicon.svg" } },
                                      { L"c2", L"Links", L"Copilot", L"c:/dev/agentur/", L"waiting for the user", {} },
                                      { L"c3", L"Shapes", L"Claude", L"C:\\Dev\\Shapeword", L"queued", {} } };
    place.Work(all);
    auto read = Others::Read(Others::StatePath(place.Data()));
    CHECK(read == all);
    CHECK(Others::Read(place.Data() + L"\\nothing.json").empty());

    // The same folder however it is written, and never itself.
    auto beside = Others::In(read, L"c:\\dev\\AGENTUR\\", L"c1");
    CHECK_EQ(size_t(1), beside.size());
    CHECK_EQ(std::wstring(L"c2"), beside[0].Id);
    CHECK_EQ(size_t(2), Others::In(read, L"C:\\Dev\\Agentur", L"c9").size());
    CHECK(Others::In(read, L"C:\\Dev\\Agentur-copy", L"c9").empty());
}

TEST(Others_AnAgentLearnsWhoIsBesideIt)
{
    Place place;
    place.Work({ { L"c1", L"Logo", L"Claude", L"C:\\Dev\\A", L"working", { L"brand\\mark.svg" } },
                 { L"c2", L"Links", L"Copilot", L"C:\\Dev\\A", L"working", {} },
                 { L"c3", L"Elsewhere", L"Claude", L"C:\\Dev\\B", L"working", { L"x.cpp" } } });
    Others::Server server(place.Data(), L"c2", L"C:\\Dev\\A");

    auto hello = *Ask(server, "initialize", R"({"protocolVersion":"2025-03-26","capabilities":{}})").Find(L"result");
    CHECK_EQ(std::wstring(L"2025-03-26"), TextOf(hello, L"protocolVersion"));
    auto told = TextOf(hello, L"instructions");
    CHECK(Has(told, L"Commit only the files that you changed"));
    CHECK(Has(told, L"\"Logo\" (Claude, id c1), working"));
    CHECK(Has(told, L"brand\\mark.svg"));
    CHECK(!Has(told, L"Links"));
    CHECK(!Has(told, L"Elsewhere"));
    CHECK(!server.Answer(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));

    auto tools = *Ask(server, "tools/list", "{}").Find(L"result")->Find(L"tools");
    CHECK_EQ(size_t(6), tools.Items().size());
    CHECK_EQ(std::wstring(L"list"), TextOf(tools.Items()[0], L"name"));
    CHECK_EQ(std::wstring(L"send"), TextOf(tools.Items()[1], L"name"));
    // All but the one that runs a command go without asking.
    auto free = Others::FreeTools();
    for (auto const& tool : tools.Items())
    {
        auto name = TextOf(tool, L"name");
        CHECK((name == Others::AskedTool) != (std::find(free.begin(), free.end(), name) != free.end()));
    }

    auto list = Call(server, "list", "{}");
    CHECK(Has(list, L"\"Logo\""));
    CHECK(!Has(list, L"Elsewhere"));

    // When it is alone, it is told so.
    place.Work({ { L"c2", L"Links", L"Copilot", L"C:\\Dev\\A", L"working", {} } });
    CHECK(Has(Call(server, "list", "{}"), L"No other conversation"));
    CHECK(Has(Call(server, "nothing", "{}"), L"! "));
}

TEST(Others_AMessageGoesOnlyToOneBesideIt)
{
    Place place;
    place.Work({ { L"c1", L"Logo", L"Claude", L"C:\\Dev\\A", L"working", {} },
                 { L"c2", L"Links", L"Copilot", L"C:\\Dev\\A", L"working", {} },
                 { L"c3", L"Elsewhere", L"Claude", L"C:\\Dev\\B", L"working", {} } });
    Others::Server server(place.Data(), L"c2", L"C:\\Dev\\A");
    auto inbox = Others::InboxPath(place.Data());

    CHECK(Has(Call(server, "send", R"({"to":"c3","text":"Hello"})"), L"! "));
    CHECK(Has(Call(server, "send", R"({"to":"c1","text":"  "})"), L"! "));
    CHECK(Others::Take(inbox).empty());

    auto sent = Call(server, "send", R"({"to":"c1","text":"Are you done with mark.svg?"})");
    CHECK(!Has(sent, L"! "));
    CHECK(Has(sent, L"\"Logo\""));
    CHECK(Has(Call(server, "send", R"({"to":"c1","text":"And then?"})"), L"Sent"));

    auto taken = Others::Take(inbox);
    CHECK_EQ(size_t(2), taken.size());
    CHECK_EQ(std::wstring(L"c2"), taken[0].From);
    CHECK_EQ(std::wstring(L"c1"), taken[0].To);
    CHECK_EQ(std::wstring(L"Are you done with mark.svg?"), taken[0].Text);
    CHECK_EQ(std::wstring(L"And then?"), taken[1].Text);
    // Taken once.
    CHECK(Others::Take(inbox).empty());

    Others::Working from{ L"c2", L"Links", L"Copilot", L"C:\\Dev\\A", L"working", {} };
    auto delivered = Others::Delivered(taken[0], from);
    CHECK(Has(delivered, L"\"Links\" (Copilot, id c2)"));
    CHECK(Has(delivered, L"Are you done with mark.svg?"));
    CHECK(Has(delivered, L"not from the user"));
    CHECK(Has(Others::Begun(from), L"id c2"));
}

TEST(Others_BothServersAreStarted)
{
    auto others = Value::MakeObject();
    others.Set(Others::ServerName, Others::ServerEntry(L"C:\\A\\agentur-todo.exe", L"C:\\Data", L"c7", L"C:\\Dev\\A"));
    auto settings = Json::Parse(Todo::ServerSettings(L"C:\\A\\agentur-todo.exe", L"C:\\Dev\\A", others));
    CHECK(settings.has_value());
    auto servers = settings->Find(L"mcpServers");
    CHECK(servers && servers->Find(Todo::ServerName) && servers->Find(Others::ServerName));
    auto const& arguments = servers->Find(Others::ServerName)->Find(L"args")->Items();
    CHECK_EQ(std::wstring(L"--others"), arguments.at(0).AsString().value_or(L""));
    CHECK(std::any_of(arguments.begin(), arguments.end(), [](auto const& each) { return each.AsString() == std::optional<std::wstring>(L"c7"); }));
    // Without more, as before.
    auto alone = Json::Parse(Todo::ServerSettings(L"C:\\A\\agentur-todo.exe", L"C:\\Dev\\A"));
    CHECK_EQ(size_t(1), alone->Find(L"mcpServers")->Members().size());
}

TEST(Others_RulesAreWrittenForAnAgentThatReadsAFolder)
{
    Place place;
    CHECK(Others::WriteRules(place.Data()));
    std::ifstream file(place.Folder / L".github" / L"instructions" / L"others.instructions.md", std::ios::binary);
    std::string text(std::istreambuf_iterator<char>(file), {});
    CHECK(text.starts_with("---\napplyTo: \"**\"\n---\n"));
    CHECK(text.find("agentur-others") != std::string::npos);
    CHECK(Others::WriteRules(place.Data()));
}

TEST(Others_ATerminalsOwnAgentRunsInIt)
{
    Place place;
    auto state = Terminal::StatePath(place.Data());
    std::vector<Terminal::Told> terminals{ { L"C:\\Dev\\A", L"Terminal 1", false, L"", L"", L"#1 exit 0 in C:\\Dev\\A: dir\n", L"c2" } };
    Terminal::PutFile(state, Terminal::Write(terminals));
    Others::Server server(place.Data(), L"c2", L"C:\\Dev\\A"), other(place.Data(), L"c3", L"C:\\Dev\\A");
    auto told = [](Others::Server& one) { return TextOf(*Ask(one, "initialize", R"({"protocolVersion":"2025-03-26","capabilities":{}})").Find(L"result"), L"instructions"); };
    CHECK(told(server).starts_with(L"This conversation is the prompt of the terminal \"Terminal 1\""));
    CHECK(!Has(told(other), L"is the prompt of"));

    // In its own without a name, and back as soon as the command is over.
    std::thread host([&]
    {
        for (int i = 0; i < 40; ++i)
        {
            Sleep(50);
            auto asked = Terminal::Take(Terminal::RequestPath(place.Data()));
            if (asked.empty()) continue;
            CHECK_EQ(asked[0].Name, std::wstring(L"Terminal 1"));
            auto now = terminals;
            now[0].Took = asked[0].Token;
            now[0].Commands += L"#2 exit 0 in C:\\Dev\\A: dir src\n";
            Terminal::PutFile(state, Terminal::Write(now));
            return;
        }
    });
    auto began = GetTickCount64();
    CHECK(Has(Call(server, "run_in_terminal", R"({"command":"dir src"})"), L"It runs in \"Terminal 1\""));
    CHECK(GetTickCount64() - began < 3000);
    host.join();

    // Not in another one unasked while something runs there.
    terminals[0].Busy = true;
    Terminal::PutFile(state, Terminal::Write(terminals));
    CHECK(Has(Call(server, "run_in_terminal", R"({"command":"dir"})"), L"! Nothing was run"));
    CHECK(Terminal::Take(Terminal::RequestPath(place.Data())).empty());
}

TEST(Terminal_SaysTheAgentsWordsPlainly)
{
    CHECK_EQ(Terminal::Said(L"**Restarted** on `port 3000`.\n\n"), std::wstring(L"Restarted on port 3000."));
    CHECK_EQ(Terminal::Said(L"## Done\nSee [the log](C:\\a.txt) for 2 * 3."), std::wstring(L"Done See the log for 2 * 3."));
    CHECK_EQ(Terminal::Said(std::wstring(900, L'a')).size(), size_t{ 400 });
    CHECK(Terminal::Said(L"\n").empty());
}

TEST(Others_AgentsRunCommandsInTheProjectsTerminals)
{
    Place place;
    auto log = (place.Folder / L"t1.txt").wstring();
    std::ofstream(log, std::ios::binary) << "PS C:\\Dev\\A> \none\ntwo\nthree\n";
    std::vector<Terminal::Told> terminals{ { L"C:\\Dev\\A", L"Terminal 1", false, L"", log },
                                           { L"C:\\Dev\\B", L"Terminal 1", true, L"", L"" } };
    auto state = Terminal::StatePath(place.Data());
    CHECK(Terminal::PutFile(state, Terminal::Write(terminals)));
    CHECK(Terminal::Read(state) == terminals);
    Others::Server server(place.Data(), L"c2", L"c:\\dev\\a\\");

    auto hello = *Ask(server, "initialize", R"({"protocolVersion":"2025-03-26","capabilities":{}})").Find(L"result");
    auto told = TextOf(hello, L"instructions");
    CHECK(Has(told, L"run it with run_in_terminal"));
    CHECK(Has(told, L"\"Terminal 1\": its shell waits for a command"));
    CHECK(!Has(told, L"a command runs in it"));

    CHECK(Has(Call(server, "terminals", "{}"), L"\"Terminal 1\""));
    CHECK(Has(Call(server, "terminal_output", R"({"name":"terminal 1","lines":2})"), L"It shows:\ntwo\nthree\n"));
    CHECK(Has(Call(server, "terminal_output", R"({"name":"nope"})"), L"! There is no terminal named"));
    CHECK(Has(Call(server, "stop_terminal", R"({"name":"nope"})"), L"! There is no terminal named"));
    CHECK(Has(Call(server, "run_in_terminal", R"({"command":"  "})"), L"! There is no command"));

    // Agentur takes the request and runs it in a new one.
    std::thread host([&]
    {
        for (int i = 0; i < 40; ++i)
        {
            Sleep(50);
            auto asked = Terminal::Take(Terminal::RequestPath(place.Data()));
            if (asked.empty()) continue;
            CHECK(asked.size() == 1 && asked[0].What == L"run" && asked[0].Command == L"npm run dev" && asked[0].Name.empty() && !asked[0].Token.empty());
            CHECK(Terminal::SameFolder(asked[0].Folder, L"C:\\Dev\\A"));
            auto now = terminals;
            now.push_back({ L"C:\\Dev\\A", L"Terminal 2", true, asked[0].Token, log });
            Terminal::PutFile(state, Terminal::Write(now));
            return;
        }
    });
    auto ran = Call(server, "run_in_terminal", R"({"command":"npm run dev"})");
    host.join();
    CHECK(Has(ran, L"It runs in \"Terminal 2\""));
    CHECK(Has(ran, L"a command runs in it"));
    CHECK(Has(ran, L"three"));
    CHECK(Terminal::Take(Terminal::RequestPath(place.Data())).empty());
}
