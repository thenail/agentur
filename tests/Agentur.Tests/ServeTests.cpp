#include "Test.h"
#include "Recording.h"
#include "Serve/Serve.h"
#include "Store/Store.h"
#include "Times.h"
#include "Ui/MainModel.h"
#include <windows.h>
#include <filesystem>
#include <fstream>

using namespace Agentur::Core;
namespace fs = std::filesystem;

namespace
{
    struct Place
    {
        fs::path Folder = fs::temp_directory_path() / (L"agentur-serve-" + std::to_wstring(GetCurrentProcessId()));
        Place() { fs::remove_all(Folder); fs::create_directories(Folder); }
        ~Place() { std::error_code e; fs::remove_all(Folder, e); }
        void Put(fs::path const& name, std::string const& text) const
        {
            fs::create_directories((Folder / name).parent_path());
            std::ofstream(Folder / name, std::ios::binary) << text;
        }
    };

    std::wstring Commands(std::vector<Serve::Server> const& servers)
    {
        std::wstring all;
        for (auto const& each : servers) all += each.Name + L"=" + each.Command + L";";
        return all;
    }
}

TEST(Serve_KeptAsJsonWithoutWhatIsWrong)
{
    std::vector<Serve::Server> servers{ { L"dev", L"npm run dev" }, { L"api", L"dotnet watch" } };
    CHECK(Serve::Split(Serve::Join(servers)) == servers);
    CHECK(Serve::Join({}).empty());
    CHECK(Serve::Split(L"").empty());
    CHECK(Serve::Split(L"not json").empty());
    // Without a name or a command, a second "dev", and spaces around.
    auto parsed = Serve::Split(LR"([{"name":"dev","command":"npm run dev"},{"name":"","command":"x"},{"name":"y","command":"  "},{"name":"DEV","command":"vite"},{"name":"  web ","command":" vite\n--port 1 "}])");
    CHECK_EQ(std::wstring(L"dev=npm run dev;web=vite --port 1;"), Commands(parsed));
}

TEST(Serve_NoMoreThanTen)
{
    auto all = Json::Value::MakeArray();
    for (int i = 0; i < 14; ++i)
    {
        auto one = Json::Value::MakeObject();
        one.Set(L"name", L"s" + std::to_wstring(i));
        one.Set(L"command", L"run");
        all.Append(one);
    }
    CHECK_EQ(Serve::Most, Serve::FromJson(&all).size());
}

TEST(Serve_IdsNameTheProject)
{
    auto id = Serve::IdOf(12, L"dev server");
    CHECK_EQ(std::wstring(L"s12:dev server"), id);
    auto back = Serve::FromId(id);
    CHECK(back && back->first == 12 && back->second == L"dev server");
    CHECK(!Serve::FromId(L"c12"));
    CHECK(!Serve::FromId(L"s:dev"));
    CHECK(!Serve::FromId(L"sx:dev"));
    CHECK(!Serve::FromId(L"s12:"));
}

TEST(Serve_FreeName)
{
    std::vector<Serve::Server> there{ { L"dev", L"a" }, { L"dev 2", L"b" } };
    CHECK_EQ(std::wstring(L"Dev 3"), Serve::FreeName(there, L"Dev"));
    CHECK_EQ(std::wstring(L"watch"), Serve::FreeName(there, L"watch"));
    CHECK_EQ(std::wstring(L"server"), Serve::FreeName(there, L"  "));
}

TEST(Serve_SuggestsScriptsWithTheirPackageManager)
{
    Place place;
    place.Put(L"package.json", R"({ "scripts": { "build": "tsc", "dev": "vite", "preview": "vite preview" } })");
    CHECK_EQ(std::wstring(L"dev=npm run dev;preview=npm run preview;"), Commands(Serve::Suggest(place.Folder.wstring())));
    place.Put(L"pnpm-lock.yaml", "");
    CHECK_EQ(std::wstring(L"dev=pnpm dev;preview=pnpm preview;"), Commands(Serve::Suggest(place.Folder.wstring())));
    // Not what is there already.
    CHECK_EQ(std::wstring(L"preview=pnpm preview;"), Commands(Serve::Suggest(place.Folder.wstring(), { { L"web", L"pnpm dev" } })));
}

TEST(Serve_SuggestsTasksThatKeepRunning)
{
    Place place;
    place.Put(L".vscode/tasks.json", R"({
        // VS Code allows comments
        "version": "2.0.0",
        "tasks": [
            { "label": "build", "type": "shell", "command": "make" },
            { "label": "watch", "type": "npm", "script": "watch", "isBackground": true, },
            { "label": "api", "type": "shell", "command": "dotnet", "args": ["watch", "run"], "isBackground": true,
              "options": { "cwd": "${workspaceFolder}/api" } },
            { "label": "odd", "type": "shell", "command": "${input:what}", "isBackground": true }, /* left out */
        ]
    })");
    CHECK_EQ(std::wstring(L"watch=npm run watch;api=cd /d \"api\" && dotnet watch run;"), Commands(Serve::Suggest(place.Folder.wstring())));
    CHECK(Serve::Suggest((place.Folder / L"nothing").wstring()).empty());
}

TEST(Serve_WithoutComments)
{
    auto kept = Json::Parse(Serve::WithoutComments(L"{\"a\": \"// not\", /* x */\"b\": [1, 2,] }"));
    CHECK(kept && Json::TextOf(*kept, L"a") == L"// not" && kept->Find(L"b")->Items().size() == 2);
    auto parsed = Json::Parse(Serve::WithoutComments(L"{ \"a\": \"x\\\"//y\", // z\n \"b\": [1,], }"));
    CHECK(parsed && Json::TextOf(*parsed, L"a") == L"x\"//y");
}

TEST(Serve_FindsLocalAddresses)
{
    CHECK_EQ(std::wstring(L"http://localhost:5173/"), Serve::FindUrl(L"  \x279C  Local:   http://localhost:5173/"));
    CHECK_EQ(std::wstring(L"http://localhost:3000/"), Serve::FindUrl(L"Listening on http://0.0.0.0:3000"));
    CHECK_EQ(std::wstring(L"https://127.0.0.1:8443/app"), Serve::FindUrl(L"Serving at https://127.0.0.1:8443/app."));
    CHECK_EQ(std::wstring(L"http://[::1]:8080/"), Serve::FindUrl(L"(http://[::1]:8080)"));
    CHECK_EQ(std::wstring(L"http://localhost:4200/"), Serve::FindUrl(L"see https://angular.dev, then http://localhost:4200/"));
    CHECK(Serve::FindUrl(L"Network: http://192.168.1.5:5173/").empty());
    CHECK(Serve::FindUrl(L"nothing here").empty());
}

TEST(Serve_OutputInLines)
{
    Serve::Output output;
    output.Feed("one\r\ntw");
    CHECK_EQ(size_t(2), output.Count());
    auto lines = output.From(0);
    CHECK_EQ(std::wstring(L"one"), lines[0].Plain());
    CHECK_EQ(std::wstring(L"tw"), lines[1].Plain());
    output.Feed("o\nthree\n");
    CHECK_EQ(std::wstring(L"one\ntwo\nthree\n"), output.Text(10));
    CHECK_EQ(std::wstring(L"three\n"), output.Text(1));
    auto before = output.Changes();
    output.Feed("progress 10%\rprogress 90%");
    CHECK(output.Changes() > before);
    CHECK_EQ(std::wstring(L"progress 90%"), output.From(3)[0].Plain());
}

TEST(Serve_OutputColours)
{
    Serve::Output output;
    output.Feed("\x1b[32m\x1b[1mVITE\x1b[22m ready\x1b[39m in \x1b[1m300\x1b[0m ms\x1b]0;title\x07\x1b[2K\n");
    auto line = output.From(0)[0];
    CHECK_EQ(std::wstring(L"VITE ready in 300 ms"), line.Plain());
    CHECK_EQ(size_t(5), line.Parts.size());
    CHECK(line.Parts[0] == (Serve::Part{ L"VITE", L"f2 b" }));
    CHECK(line.Parts[1] == (Serve::Part{ L" ready", L"f2" }));
    CHECK(line.Parts[2] == (Serve::Part{ L" in ", L"" }));
    CHECK(line.Parts[3] == (Serve::Part{ L"300", L"b" }));
    // A colour goes on to the next line, until it is reset.
    output.Feed("\x1b[91merror\nstill\x1b[m\nplain\n");
    auto lines = output.From(1);
    CHECK(lines[0].Parts[0].Look == L"f9");
    CHECK(lines[1].Parts[0].Look == L"f9");
    CHECK(lines[2].ToJson().AsString() == std::wstring(L"plain"));
    CHECK(lines[0].ToJson().GetKind() == Json::Value::Kind::Array);
    // 256 colours: the first 16 only.
    output.Feed("\x1b[38;5;3ma\x1b[38;5;200mb\x1b[38;2;1;2;3mc\x1b[0m\n");
    auto many = output.From(4)[0];
    CHECK(many.Parts[0] == (Serve::Part{ L"a", L"f3" }));
    CHECK(many.Parts[1] == (Serve::Part{ L"bc", L"" }));
}

TEST(Serve_OutputTextAndAddress)
{
    Serve::Output output;
    // UTF-8 split in the middle of a character.
    std::string word = "\xE2\x9E\x9C  Local:   \x1b[36mhttp://localhost:\x1b[1m5173\x1b[22m/\x1b[39m\n";
    output.Feed(word.substr(0, 1));
    output.Feed(word.substr(1));
    CHECK_EQ(std::wstring(L"\x279C  Local:   http://localhost:5173/"), output.From(0)[0].Plain());
    CHECK_EQ(std::wstring(L"http://localhost:5173/"), output.Url());
    output.Feed("Network: http://localhost:9999/\n");
    CHECK_EQ(std::wstring(L"http://localhost:5173/"), output.Url());
    output.Clear();
    CHECK(output.Url().empty());
    CHECK_EQ(size_t(0), output.Count());
    CHECK_EQ(size_t(2), output.First());
}

TEST(Serve_OutputShowsWhatWasTyped)
{
    Serve::Output output;
    output.Feed("Ready\n\x1b[33mOverwrite? (y/n) ");
    output.Typed(L"y");
    output.Feed("done\x1b[0m\n");
    auto lines = output.From(0);
    CHECK_EQ(size_t(3), lines.size());
    CHECK_EQ(std::wstring(L"Overwrite? (y/n) y"), lines[1].Plain());
    CHECK(lines[1].Parts.size() == 2 && lines[1].Parts[0].Look == L"f3" && lines[1].Parts[1].Look == L"in");
    // On the line below, with the colour it had.
    CHECK_EQ(std::wstring(L"done"), lines[2].Plain());
    CHECK_EQ(std::wstring(L"f3"), lines[2].Parts[0].Look);
    CHECK_EQ(size_t(3), output.Ended());
    // Only Enter: an empty line, also when nothing was on it.
    output.Typed(L"");
    CHECK_EQ(size_t(4), output.Count());
    CHECK(output.From(3)[0].Parts.empty());
}

TEST(Serve_OutputKeepsTheLatest)
{
    Serve::Output output;
    std::string many;
    for (size_t i = 0; i < Serve::MostLines + 5; ++i) many += "line " + std::to_string(i) + "\n";
    output.Feed(many);
    CHECK_EQ(Serve::MostLines, output.Count());
    CHECK_EQ(size_t(5), output.First());
    CHECK_EQ(std::wstring(L"line 5"), output.From(0)[0].Plain());
    CHECK_EQ(size_t(1), output.From(Serve::MostLines + 4).size());
    // A line that never ends does not grow for ever.
    output.Feed(std::string(Serve::MostLine * 5, 'x'));
    CHECK(output.From(0).back().Plain().size() <= Serve::MostLine + 1);
}

TEST(Serve_StoreKeepsThem)
{
    auto path = (fs::temp_directory_path() / (L"agentur-serve-" + std::to_wstring(GetCurrentProcessId()) + L".db")).wstring();
    DeleteFileW(path.c_str());
    {
        Store::Store store(path);
        auto project = store.ProjectFor(L"C:\\Dev\\Web");
        project.Servers = { { L"dev", L"npm run dev" } };
        store.Put(project);
    }
    {
        Store::Store store(path);
        auto project = store.ProjectFor(L"C:\\Dev\\Web");
        CHECK_EQ(std::wstring(L"dev=npm run dev;"), Commands(project.Servers));
    }
    for (auto end : { L"", L"-wal", L"-shm" }) DeleteFileW((path + end).c_str());
}

TEST(Serve_RowsFirstUnderTheirProject)
{
    double now = Time::Parse(L"2026-12-25T12:00:00Z");
    std::vector<Json::Value> conversations, servers;
    auto conversation = Json::Value::MakeObject();
    conversation.Set(L"id", L"c1");
    conversation.Set(L"title", L"Fix it");
    conversation.Set(L"project", 1);
    conversation.Set(L"used", now - 1000);
    conversations.push_back(conversation);
    auto server = [&](wchar_t const* name, int project, wchar_t const* state, int code = 0)
    {
        auto one = Json::Value::MakeObject();
        one.Set(L"id", Serve::IdOf(project, name));
        one.Set(L"project", project);
        one.Set(L"name", name);
        one.Set(L"command", L"npm run dev");
        one.Set(L"state", state);
        one.Set(L"code", code);
        one.Set(L"url", L"http://localhost:5173/");
        servers.push_back(one);
    };
    server(L"dev", 1, L"running");
    server(L"api", 1, L"failed", 3);
    server(L"web", 1, L"stopped");
    // Shown though it has no conversation.
    server(L"docs", 2, L"running");
    Ui::MainModel model;
    model.SetConversations(conversations);
    model.SetServers(servers);
    model.SetProjects({ { 1, L"C:\\Dev\\One" }, { 2, L"C:\\Dev\\Two" } });
    auto rows = model.Rows(now, Recording::English().Say, L"en-US");
    std::wstring order;
    for (auto const& row : rows) order += (row.Is == Ui::Row::Kind::Server ? L"$" : row.Is == Ui::Row::Kind::Project ? L"#" : L"") + row.Id + L" ";
    CHECK_EQ(std::wstring(L"#1 $s1:dev $s1:api $s1:web c1 #2 $s2:docs "), order);
    CHECK(rows[1].Shows == Ui::Sign::Background);
    CHECK(rows[1].Tip.find(L"http://localhost:5173/") != std::wstring::npos);
    CHECK(rows[2].Shows == Ui::Sign::Failed);
    CHECK(rows[2].Second.find(L"3") != std::wstring::npos);
    CHECK(rows[3].Shows == Ui::Sign::None);
    CHECK(rows[3].When.empty());
    CHECK(rows[6].Shows == Ui::Sign::Background);
}
