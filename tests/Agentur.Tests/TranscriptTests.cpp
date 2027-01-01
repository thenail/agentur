#include "Test.h"
#include "Git/View.h"
#include "Recording.h"
#include "Agents/Claude/Transcript.h"
#include "Chat/Describe.h"
#include "Chat/Progress.h"
#include "Chat/Runs.h"
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace Agentur::Core;
using Chat::Item;
using Chat::Kind;
using Chat::State;
namespace Transcript = Agentur::Core::Agents::Claude::Transcript;

namespace
{
    /// A made-up file in Claude Code's form.
    struct Made
    {
        std::filesystem::path Folder = std::filesystem::temp_directory_path() / (L"agentur-transcript-" + std::to_wstring(GetCurrentProcessId()));
        std::filesystem::path Path = Folder / L"11111111-2222-3333-4444-555555555555.jsonl";
        int Minute{ 0 };
        std::vector<long long> Places;

        Made() { std::filesystem::create_directories(Folder); }
        ~Made() { std::error_code e; std::filesystem::remove_all(Folder, e); }

        std::string About()
        {
            char text[200];
            sprintf_s(text, R"("cwd":"C:\\Dev\\Demo","sessionId":"s","isSidechain":false,"timestamp":"2026-12-25T10:%02d:%02d.000Z")", Minute / 60 % 60, Minute % 60);
            ++Minute;
            return text;
        }
        void Add(std::string const& line)
        {
            std::ofstream file(Path, std::ios::binary | std::ios::app);
            Places.push_back(static_cast<long long>(std::filesystem::exists(Path) ? std::filesystem::file_size(Path) : 0));
            file << line << "\n";
        }
        void User(std::string const& content, std::string const& more = "")
        {
            Add(R"({"type":"user",)" + About() + more + R"(,"message":{"role":"user","content":)" + content + "}}");
        }
        void Claude(std::string const& blocks, std::string const& more = "", std::string const& usage = R"({"input_tokens":3,"output_tokens":4})")
        {
            auto id = std::to_string(Minute);
            Add(R"({"type":"assistant",)" + About() + more + R"(,"message":{"id":"m)" + id + R"(","role":"assistant","model":"claude-x","content":)" + blocks + R"(,"usage":)" + usage + "}}");
        }
        void Result(std::string const& id, std::string const& content, std::string const& more = "")
        {
            User(R"([{"type":"tool_result","tool_use_id":")" + id + R"(","content":)" + content + "}]", more);
        }
        long long Size() const { return Transcript::SizeOf(Path.wstring()); }
        Transcript::Page All(int count = 1000) const { return Transcript::Before(Path.wstring(), Size(), count); }
    };

    std::vector<Item> Of(Transcript::Page const& page, Kind kind)
    {
        std::vector<Item> found;
        for (auto const& item : page.Session->Items())
            if (item.Kind == kind && !item.Removed) found.push_back(item);
        return found;
    }
}

TEST(Transcript_ReadsAConversation)
{
    Made made;
    made.Add(R"({"type":"file-history-snapshot","snapshot":{}})");
    made.User(R"("<system-reminder>Behind the scenes</system-reminder>Fix the parser")");
    made.Claude(R"([{"type":"thinking","thinking":"Hm."},{"type":"text","text":"I will look."}])");
    made.Claude(R"([{"type":"tool_use","id":"t1","name":"Bash","input":{"command":"ls","description":"List files"}}])");
    made.Result("t1", R"("a.cpp")", R"(,"toolUseResult":{"stdout":"a.cpp"})");
    made.User(R"("Caveat: not said by a person")", R"(,"isMeta":true)");
    made.User(R"([{"type":"text","text":"[Request interrupted by user]"}])");
    made.User(R"([{"type":"text","text":"See"},{"type":"image","source":{"type":"base64","media_type":"image/png","data":"QUJD"}}])");
    made.Add(R"({"type":"attachment",)" + made.About() + R"(,"attachment":{"type":"queued_command","origin":{"kind":"human"},"prompt":[{"type":"text","text":"And this"}]}})");
    made.Add(R"({"type":"attachment",)" + made.About() + R"(,"attachment":{"type":"queued_command","origin":{"kind":"task-notification"},"prompt":"<task-id>1</task-id>"}})");
    made.Add(R"({"type":"ai-title","aiTitle":"Fix the parser's end","sessionId":"s"})");
    made.Add(R"({"type":"assist)"); // being written

    auto page = made.All();
    CHECK_EQ(page.From, 0LL);
    auto users = Of(page, Kind::User);
    CHECK_EQ(users.size(), size_t{ 3 });
    CHECK_EQ(users[0].Text, std::wstring(L"Fix the parser"));
    CHECK_EQ(users[1].Images.at(0), std::wstring(L"data:image/png;base64,QUJD"));
    CHECK_EQ(users[2].Text, std::wstring(L"And this"));
    CHECK_EQ(Of(page, Kind::Answer).at(0).Text, std::wstring(L"I will look."));
    CHECK(Of(page, Kind::Activity).at(0).State == State::Done);
    CHECK_EQ(Of(page, Kind::Notice).size(), size_t{ 1 });
    CHECK(!page.Session->Working());

    auto summary = Transcript::Summarize(made.Path.wstring());
    CHECK(summary.has_value());
    CHECK_EQ(summary->Title, std::wstring(L"Fix the parser's end"));
    CHECK_EQ(summary->Folder, std::wstring(L"C:\\Dev\\Demo"));
    CHECK_EQ(summary->SessionId, made.Path.stem().wstring());
    CHECK_EQ(summary->Context.Used, 7.0);
    CHECK(summary->Time > 1.7e12);
}

TEST(Progress_CountsFromTheLastMessage)
{
    // A message given while the agent works goes into the turn under way.
    Item asked, step, again, later;
    asked.Kind = Kind::User; asked.Started = 1000;
    step.Kind = Kind::Activity; step.Name = L"Read"; step.State = State::Done; step.Started = 2000;
    again.Kind = Kind::User; again.Started = 60000;
    later.Kind = Kind::Activity; later.Name = L"Read"; later.State = State::Done; later.Started = 61000;
    std::vector<Item const*> all{ &asked, &step, &again, &later };
    auto progress = Chat::ProgressOf(all, 1000, Recording::English());
    CHECK_EQ(progress.Since, 60000.0);
    CHECK_EQ(progress.Steps, std::wstring(L"1 step"));
    CHECK_EQ(Chat::ProgressOf(all, 0, Recording::English()).Since, 0.0);
}

TEST(Progress_SubAgentsOfTheTurn)
{
    auto call = [](wchar_t const* id, wchar_t const* what, State state)
    {
        Item made;
        made.Id = id; made.Kind = Kind::Activity; made.Name = L"Agent"; made.State = state; made.Started = 1000;
        made.Input = Json::Value::MakeObject();
        made.Input.Set(L"description", what);
        made.Input.Set(L"subagent_type", L"Explore");
        return made;
    };
    auto step = [](wchar_t const* parent, State state)
    {
        Item made;
        made.Parent = parent; made.Kind = Kind::Activity; made.Name = L"Bash"; made.State = state; made.Started = 2000;
        made.Input = Json::Value::MakeObject();
        made.Input.Set(L"command", L"ls");
        return made;
    };
    Item first, second;
    first.Kind = second.Kind = Kind::User;
    // Of an earlier turn: done, or still at work in the background.
    auto old = call(L"a", L"Old", State::Done), sent = call(L"b", L"Sent away", State::Done);
    sent.Details = Json::Value::MakeObject();
    sent.Details.Set(L"task", L"task:1");
    Item task;
    task.Id = L"task:1"; task.Kind = Kind::Task; task.State = State::Running;
    auto now = call(L"c", L"Search the web", State::Running), done = call(L"d", L"Read the docs", State::Done);
    done.Ended = 5000;
    auto one = step(L"c", State::Done), two = step(L"c", State::Running);
    now.Details = Json::Value::MakeObject();
    std::vector<Item const*> all{ &first, &old, &sent, &task, &second, &now, &one, &two, &done };
    auto agents = Chat::SubAgentsOf(all, Recording::English());
    CHECK_EQ(agents.size(), size_t(3));
    CHECK_EQ(agents[0].Id, std::wstring(L"b"));
    CHECK(agents[0].Background && agents[0].Running());
    CHECK_EQ(agents[1].Name, std::wstring(L"Search the web"));
    CHECK_EQ(agents[1].Type, std::wstring(L"Explore"));
    CHECK_EQ(agents[1].Steps, 2);
    CHECK(!agents[1].Doing.empty());
    CHECK(agents[2].State == State::Done && agents[2].Ended == 5000.0 && agents[2].Doing.empty());
    // What it says of itself comes first.
    now.Details.Set(L"progress", L"Reading pages");
    CHECK_EQ(Chat::SubAgentsOf(all, Recording::English())[1].Doing, std::wstring(L"Reading pages"));
    // Once the background one is over, only this turn's are left.
    task.State = State::Done;
    CHECK_EQ(Chat::SubAgentsOf(all, Recording::English()).size(), size_t(2));
}

TEST(Transcript_FollowedInAnotherProgram)
{
    auto usage = [](std::string const& why) { return R"({"input_tokens":3,"output_tokens":4},"stop_reason":")" + why + "\""; };
    auto seems = [](Made const& made) { return made.All().Session->SeemsAtWork(); };
    Made made;
    made.User(R"("Fix it")");
    CHECK(seems(made));
    made.Claude(R"([{"type":"thinking","thinking":"","signature":"x"}])", "", usage("tool_use"));
    made.Claude(R"([{"type":"tool_use","id":"t1","name":"Bash","input":{"command":"cd /c; make","run_in_background":true}}])", "", usage("tool_use"));
    CHECK(seems(made));
    auto progress = [&]
    {
        auto page = made.All();
        std::vector<Item const*> all;
        for (auto const& item : page.Session->Items()) all.push_back(&item);
        CHECK(page.Session->AtWorkSince() == all.front()->Started);
        return Chat::ProgressOf(all, page.Session->AtWorkSince(), Recording::English());
    };
    CHECK_EQ(progress().Line, std::wstring(L"Running a command\x2026"));
    CHECK_EQ(progress().Steps, std::wstring(L"1 step"));
    made.Result("t1", R"("ok")", R"(,"toolUseResult":{"stdout":"ok"})");
    CHECK(seems(made));
    CHECK_EQ(progress().Line, std::wstring(L"Thinking\x2026"));
    made.Claude(R"([{"type":"text","text":"Fixed."}])", "", usage("end_turn"));
    CHECK(!seems(made));
    CHECK_EQ(made.All().Session->AtWorkSince(), 0.0);
    made.User(R"("<task-notification>\n<task-id>b1</task-id>\n<status>failed</status>\n<summary>Background command \"Build \"it\" all\" failed with exit code 1</summary>\n</task-notification>")", R"(,"origin":{"kind":"task-notification"})");
    CHECK(seems(made));
    made.User(R"([{"type":"text","text":"[Request interrupted by user]"}])");
    CHECK(!seems(made));

    auto page = made.All();
    auto tasks = Of(page, Kind::Task);
    CHECK_EQ(tasks.size(), size_t{ 1 });
    CHECK_EQ(tasks[0].Name, std::wstring(L"Build \"it\" all"));
    CHECK(tasks[0].State == State::Failed);
    CHECK_EQ(Of(page, Kind::User).size(), size_t{ 1 });

    // A thought whose words are kept from us took the second since what was before it.
    auto thought = Of(page, Kind::Thinking).at(0);
    auto command = Of(page, Kind::Activity).at(0);
    auto calm = Recording::English(), all = calm;
    all.Details = true;
    using Agentur::Core::Json::IsSet;
    using Agentur::Core::Json::TextOf;
    CHECK(IsSet(Chat::Describe(thought, calm), L"removed"));
    CHECK_EQ(TextOf(Chat::Describe(thought, all), L"line"), std::wstring(L"Thought for 1 s"));

    // No command stands in the line, and what it is shows only with details.
    CHECK_EQ(TextOf(Chat::Describe(command, all), L"line"), std::wstring(L"Ran a command"));
    CHECK_EQ(TextOf(Chat::Describe(command, all), L"peek"), std::wstring(L"start"));
    CHECK_EQ(TextOf(Chat::Describe(command, calm), L"peek"), std::wstring());
    // What it printed and what it warned of are in one box.
    auto warned = command;
    warned.Output.Set(L"stderr", L"\nWatch out\n");
    auto body = Chat::Describe(warned, all).Find(L"body")->Items();
    CHECK_EQ(body.size(), size_t{ 2 });
    CHECK_EQ(TextOf(body[1], L"text"), std::wstring(L"ok\nWatch out"));
    auto failed = command;
    failed.State = State::Failed;
    CHECK_EQ(TextOf(Chat::Describe(failed, calm), L"peek"), std::wstring(L"end"));
    std::vector<Item const*> two{ &command, &failed };
    CHECK_EQ(Chat::RunsIn(two, calm).size(), size_t{ 1 });
    CHECK(Chat::RunsIn(two, all).empty());
}

TEST(Transcript_QuestionsAndPlansAreCards)
{
    Made made;
    made.User(R"("go")");
    made.Claude(R"([{"type":"tool_use","id":"q1","name":"AskUserQuestion","input":{"questions":[{"question":"Which?","header":"Way","options":[{"label":"A","preview":"a | b\n  | c"},{"label":"B"}]}]}}])");
    // Asked in another program, and not answered yet.
    auto before = made.All();
    auto open = Of(before, Kind::Request);
    CHECK_EQ(open.size(), size_t{ 1 });
    CHECK(open[0].State == State::Running);
    CHECK(before.Session->SeemsToWait() && !before.Session->SeemsAtWork());
    auto view = Chat::Describe(open[0], Recording::English());
    CHECK(Json::IsSet(view, L"asked") && !Json::IsSet(view, L"open"));
    CHECK(Json::TextOf(view.Find(L"questions")->Items()[0].Find(L"options")->Items()[0], L"preview").find(L"a | b\n  | c") != std::wstring::npos);
    made.Result("q1", R"("User has answered")", R"(,"toolUseResult":{"questions":[],"answers":{"Which?":"B"}})");
    made.Claude(R"([{"type":"tool_use","id":"p1","name":"ExitPlanMode","input":{"plan":"# Do it"}}])");
    made.User(R"([{"type":"tool_result","tool_use_id":"p1","is_error":true,"content":"No"}])", R"(,"toolUseResult":"Error")");
    auto page = made.All();
    auto cards = Of(page, Kind::Request);
    CHECK_EQ(cards.size(), size_t{ 2 });
    CHECK(cards[0].State == State::Done);
    CHECK_EQ(Json::TextOf(*cards[0].Output.Find(L"answers"), L"Which?"), std::wstring(L"B"));
    CHECK(cards[1].State == State::Denied);
    CHECK(!page.Session->SeemsToWait());
}

TEST(Transcript_PagesMeet)
{
    Made made;
    for (int i = 0; i < 300; ++i)
    {
        made.User("\"question " + std::to_string(i) + "\"");
        made.Claude(R"([{"type":"text","text":"answer )" + std::to_string(i) + R"("}])");
        // Things that are not the conversation, and long.
        if (i % 50 == 20) made.Add(R"({"type":"file-history-snapshot","x":")" + std::string(3 * 1024 * 1024, 'x') + "\"}");
    }
    std::vector<std::wstring> all;
    auto end = made.Size();
    int pages = 0;
    while (end > 0)
    {
        auto page = Transcript::Before(made.Path.wstring(), end, 40);
        CHECK(page.From < end);
        CHECK(page.Session->Items().size() <= 45);
        std::vector<std::wstring> texts;
        for (auto const& item : page.Session->Items()) texts.push_back(item.Text);
        CHECK(!page.From || page.Session->Items().front().Kind == Kind::User);
        all.insert(all.begin(), texts.begin(), texts.end());
        end = page.From;
        ++pages;
    }
    CHECK_EQ(all.size(), size_t{ 600 });
    CHECK(pages > 10);
    for (int i = 0; i < 300; ++i) CHECK_EQ(all[i * 2], L"question " + std::to_wstring(i));

    // Forwards from the middle, with the same names for the same items.
    auto whole = made.All(100'000);
    auto session = std::make_unique<Agents::Claude::Session>([](std::string const&) { return false; });
    auto to = Transcript::Read(made.Path.wstring(), made.Places[100], made.Size(), *session, 10);
    CHECK_EQ(session->Items().size(), size_t{ 10 });
    auto const& items = whole.Session->Items();
    auto same = std::find_if(items.begin(), items.end(), [&](auto const& i) { return i.Id == session->Items().front().Id; });
    CHECK(same != items.end());
    CHECK_EQ(same->Text, session->Items().front().Text);
    CHECK(to > made.Places[100] && to < made.Size());

    // No clock: a big file must be listed and opened without being read whole.
    std::vector<std::wstring> words;
    Transcript::Words(made.Path.wstring(), 0, made.Size(), 200, [&](Transcript::Said const& said, bool) { if (!said.Text.empty()) words.push_back(said.Text); return true; });
    CHECK_EQ(words.front(), std::wstring(L"answer 299"));
    CHECK(words.size() > 5 && words.size() < 40);
}

TEST(Transcript_FollowsAFileThatGrows)
{
    Made made;
    made.User(R"("go")");
    auto page = made.All();
    made.Claude(R"([{"type":"tool_use","id":"t1","name":"Read","input":{"file_path":"C:\\a.txt"}}])");
    auto to = Transcript::Read(made.Path.wstring(), page.To, made.Size(), *page.Session);
    CHECK_EQ(to, made.Size());
    CHECK(Of(page, Kind::Activity).at(0).State == State::Running);
    made.Result("t1", R"("text")");
    {
        std::ofstream half(made.Path, std::ios::binary | std::ios::app);
        half << R"({"type":"user","message)";
    }
    auto next = Transcript::Read(made.Path.wstring(), to, made.Size(), *page.Session);
    CHECK(next > to && next < made.Size());
    CHECK(Of(page, Kind::Activity).at(0).State == State::Done);
    CHECK_EQ(page.Session->TakeChanged().size(), size_t{ 1 });
}

TEST(Transcript_EmptyOnesAreNotListed)
{
    Made made;
    CHECK(!Transcript::Summarize(made.Path.wstring()));
    made.Add(R"({"type":"queue-operation"})");
    made.User(R"("Caveat")", R"(,"isMeta":true)");
    CHECK(!Transcript::Summarize(made.Path.wstring()));
    // Named by what was written, when nothing better is known.
    made.User(R"("Please look at why the very long line at the start of the file is not wrapped as it should be\nmore")");
    auto title = Transcript::Summarize(made.Path.wstring())->Title;
    CHECK(title.starts_with(L"Please look at why") && title.size() < 85 && title.back() == L'\x2026');
}

TEST(Transcript_RunningAndProjects)
{
    auto running = Transcript::ParseRunning(R"({"pid":123,"sessionId":"abc","cwd":"C:\\x"})");
    CHECK(running && running->Process == 123 && running->SessionId == L"abc");
    CHECK(!Transcript::ParseRunning("{}") && !Transcript::ParseRunning("{\"pid\":"));
    CHECK_EQ(Transcript::ProjectOf(L"C:\\Dev\\X\\.claude\\worktrees\\calm-sea"), std::wstring(L"C:\\Dev\\X"));
    CHECK_EQ(Transcript::ProjectOf(L"C:\\Dev\\X"), std::wstring(L"C:\\Dev\\X"));
}

// ------------------------------------------------------------ the summary line

namespace
{
    Item Tool(std::wstring name, std::wstring path = {}, State state = State::Done)
    {
        static int number = 0;
        Item item;
        item.Id = L"r" + std::to_wstring(++number);
        item.Kind = Kind::Activity;
        item.Name = std::move(name);
        item.State = state;
        item.Input = Json::Value::MakeObject();
        item.Input.Set(item.Name == L"Bash" ? L"command" : L"file_path", path.empty() ? item.Id : path);
        return item;
    }
    std::vector<Chat::Run> Runs(std::vector<Item> const& items)
    {
        std::vector<Item const*> all;
        for (auto const& item : items) all.push_back(&item);
        return Chat::RunsIn(all, Recording::English());
    }
}

TEST(Runs_SayWhatTheyHold)
{
    Item thought;
    thought.Id = L"t";
    thought.Kind = Kind::Thinking;
    auto edit = Tool(L"Edit");
    std::vector<Item> items{ Tool(L"Bash"), thought, Tool(L"Read", L"C:\\a"), Tool(L"Read", L"C:\\a"), Tool(L"Bash", L"x", State::Failed), thought, edit, Tool(L"Grep"), Tool(L"WebSearch") };
    auto runs = Runs(items);
    CHECK_EQ(runs.size(), size_t{ 2 });
    CHECK_EQ(runs[0].Line, std::wstring(L"Ran 2 commands, read 1 file"));
    CHECK_EQ(runs[0].Failed, std::wstring(L"1 failed"));
    CHECK_EQ(runs[0].Icon, std::wstring(L"command"));
    // The thought after the last command is not in it.
    CHECK_EQ(runs[0].Members.size(), size_t{ 5 });
    CHECK_EQ(runs[0].Id, L"run:" + items[0].Id);
    CHECK_EQ(runs[1].Line, std::wstring(L"Searched 1 time, looked up 1 thing on the web"));
}

TEST(Runs_AloneIsNoRunAndSubAgentsHaveTheirOwn)
{
    auto a = Tool(L"Read"), b = Tool(L"Read"), c = Tool(L"Read"), d = Tool(L"Read", {}, State::Running);
    b.Parent = d.Parent = L"agent";
    CHECK(Runs({ a }).empty());
    CHECK(Runs({ a, b }).empty());
    auto runs = Runs({ a, b, c, d });
    CHECK_EQ(runs.size(), size_t{ 2 });
    auto of = std::find_if(runs.begin(), runs.end(), [&](auto const& r) { return r.Members[0] == b.Id; });
    CHECK(of != runs.end() && of->Running && of->Line.find(L"r") != std::wstring::npos);
    // What asks the user is never folded away.
    Item ask;
    ask.Id = L"q";
    ask.Kind = Kind::Request;
    ask.Name = L"Bash";
    ask.State = State::Open;
    CHECK(Runs({ a, ask, c }).empty());
    ask.State = State::Done;
    CHECK_EQ(Runs({ a, ask, c }).size(), size_t{ 1 });
    // A permission after the last command belongs to it, a thought does not.
    auto thought = ask;
    thought.Id = L"t";
    thought.Kind = Kind::Thinking;
    auto folded = Runs({ a, c, ask, thought });
    CHECK_EQ(folded.size(), size_t{ 1 });
    CHECK((folded[0].Members == std::vector<std::wstring>{ a.Id, c.Id, ask.Id }));
    // Answers to questions and plans stay where they can be read.
    for (auto name : { L"AskUserQuestion", L"ExitPlanMode", L"elicitation" })
    {
        ask.Name = name;
        CHECK(Runs({ a, ask, c }).empty());
    }
}

TEST(Transcript_TokensAreCountedOnce)
{
    Made made;
    made.User(R"("Go")");
    auto usage = [](int out) { return R"({"input_tokens":2,"cache_creation_input_tokens":30,"cache_read_input_tokens":400,"output_tokens":)" + std::to_string(out) + "}"; };
    made.Claude(R"([{"type":"text","text":"a \"usage\" of words"}])", R"(,"effort":"high")", usage(5));
    made.Claude(R"([{"type":"text","text":"b"}])", "", usage(7));
    std::vector<Agentur::Core::Usage::Reply> replies;
    auto take = [&](Agentur::Core::Usage::Reply reply) { replies.push_back(std::move(reply)); };
    auto to = Transcript::Replies(made.Path.wstring(), 0, take);
    CHECK_EQ(to, made.Size());
    CHECK_EQ(replies.size(), size_t{ 2 });
    CHECK_EQ(replies[0].Effort, std::wstring(L"high"));
    CHECK_EQ(replies[0].Model, std::wstring(L"claude-x"));
    CHECK(replies[0].Fresh == 2 && replies[0].Kept == 30 && replies[0].Cached == 400 && replies[0].Output == 5);
    CHECK(replies[0].Time > 0 && replies[1].Effort.empty());

    // A record being written now waits, and nothing is read twice.
    { std::ofstream file(made.Path, std::ios::binary | std::ios::app); file << R"({"type":"assistant","message":{"id":"half)"; }
    CHECK_EQ(Transcript::Replies(made.Path.wstring(), to, take), to);
    CHECK_EQ(replies.size(), size_t{ 2 });
}

TEST(Turns_SayWhatTheyChanged)
{
    auto user = [](wchar_t const* id) { Item item; item.Id = id; item.Kind = Kind::User; return item; };
    auto edit = [](wchar_t const* path, wchar_t const* before, wchar_t const* after, State state = State::Done)
    {
        auto item = Tool(L"Edit", path, state);
        item.Input.Set(L"old_string", before);
        item.Input.Set(L"new_string", after);
        return item;
    };
    auto of = [](std::vector<Item> const& items, bool from, bool over)
    {
        std::vector<Item const*> all;
        for (auto const& item : items) all.push_back(&item);
        auto setting = Recording::English();
        setting.Folder = L"C:\\garden";
        return Agentur::Core::Git::TurnChanges(all, from, over, setting);
    };
    using Agentur::Core::Json::TextOf;
    std::vector<Item> items{ user(L"u1"), edit(L"C:\\garden\\src\\a.cpp", L"x", L"y\nz"), edit(L"c:/garden/src/a.cpp", L"", L"w"), edit(L"C:\\garden\\b.cpp", L"q", L""),
                             edit(L"C:\\garden\\c.cpp", L"q", L"", State::Failed), user(L"u2"), edit(L"C:\\garden\\b.cpp", L"", L"1"), edit(L"C:\\garden\\b.cpp", L"", L"2") };
    auto turns = of(items, true, true);
    CHECK_EQ(turns.Items().size(), size_t{ 2 });
    auto const& first = turns.Items()[0];
    CHECK_EQ(TextOf(first, L"line"), std::wstring(L"2 files changed"));
    CHECK_EQ(TextOf(first, L"before"), std::wstring(L"u2"));
    CHECK(first.Find(L"added")->AsNumber() == 3.0 && first.Find(L"removed")->AsNumber() == 2.0);
    auto const& file = first.Find(L"files")->Items()[0];
    CHECK_EQ(TextOf(file, L"name"), std::wstring(L"a.cpp"));
    CHECK_EQ(TextOf(file, L"where"), std::wstring(L"src"));
    CHECK_EQ(file.Find(L"members")->Items().size(), size_t{ 2 });
    CHECK_EQ(TextOf(turns.Items()[1], L"line"), std::wstring(L"1 file changed"));
    // Not while it goes on, nor when its beginning is not here.
    CHECK_EQ(of(items, true, false).Items().size(), size_t{ 1 });
    items.erase(items.begin());
    CHECK_EQ(of(items, false, true).Items().size(), size_t{ 1 });
    // One change alone has just been seen.
    CHECK(of({ user(L"u"), edit(L"C:\\garden\\b.cpp", L"", L"1") }, true, true).Items().empty());
}

TEST(Names_StandForFilesThatWereUsed)
{
    auto call = [](wchar_t const* path)
    {
        Item item;
        item.Kind = Kind::Activity;
        item.Name = L"Read";
        item.Input = Json::Value::MakeObject();
        item.Input.Set(L"file_path", path);
        return item;
    };
    auto a = call(L"C:\\p\\src\\Chat\\chat.js"), b = call(L"C:/p/src/one/x.ts"), c = call(L"C:\\p\\src\\two\\x.ts");
    std::vector<Item const*> all{ &a, &a, &b, &c };
    CHECK_EQ(Chat::FileCalled(all, L"chat.js"), std::wstring(L"C:\\p\\src\\Chat\\chat.js"));
    CHECK_EQ(Chat::FileCalled(all, L"Chat/chat.js:12"), std::wstring(L"C:\\p\\src\\Chat\\chat.js:12"));
    CHECK_EQ(Chat::FileCalled(all, L"at.js"), std::wstring());
    CHECK_EQ(Chat::FileCalled(all, L"x.ts"), std::wstring());
    CHECK_EQ(Chat::FileCalled(all, L"one/x.ts"), std::wstring(L"C:\\p\\src\\one\\x.ts"));
    CHECK_EQ(Chat::FileCalled(all, L""), std::wstring());
    CHECK_EQ(Chat::FileCalled(all, L"x"), std::wstring());
}

TEST(Retry_OnlyOfTheErrorAtTheEnd)
{
    Item failed, said, task;
    failed.Id = L"f";
    failed.Kind = Kind::Notice;
    failed.State = State::Failed;
    failed.Name = L"failed";
    said.Kind = Kind::User;
    task.Kind = Kind::Task;
    CHECK_EQ(Chat::CanRetry({ &said, &failed, &task }), std::wstring(L"f"));
    CHECK_EQ(Chat::CanRetry({ &failed, &said }), std::wstring());
    CHECK_EQ(Chat::CanRetry({}), std::wstring());
    failed.Name = L"signIn";
    CHECK_EQ(Chat::CanRetry({ &failed }), std::wstring());
}

TEST(Output_ThatWasTooLongShowsItsBeginning)
{
    Chat::Setting setting{ [](wchar_t const* key, std::initializer_list<std::wstring_view>) { return std::wstring(key); }, L"", {}, false };
    Item item;
    item.Kind = Kind::Activity;
    item.Name = L"Bash";
    item.State = State::Failed;
    item.Input = Json::Value::MakeObject();
    item.Input.Set(L"command", L"build");
    item.Text = L"<persisted-output>\nOutput too large (34KB). Full output saved to: C:\\u\\out.txt\n\nPreview (first 2KB):\nfirst line\nsecond\n...\n</persisted-output>";
    auto text = Json::ToUtf8(Json::WriteCompact(Chat::Describe(item, setting)));
    CHECK(text.find("first line\\nsecond") != std::string::npos);
    CHECK(text.find("\"file\":\"C:\\\\u\\\\out.txt\"") != std::string::npos);
    CHECK(text.find("persisted-output") == std::string::npos && text.find("too large") == std::string::npos);
}

TEST(Change_OfSeveralEditsAtOnce)
{
    auto input = *Json::Parse(LR"({"file_path":"C:\\a.ts","edits":[{"old_string":"a","new_string":"b"},{"old_string":"c","new_string":"d"}]})");
    auto rows = Chat::ChangeOf(L"MultiEdit", input, {});
    CHECK_EQ(size_t(5), rows.size());
    CHECK_EQ(L'~', rows[2].Kind);
}

TEST(Transcript_StepsOfASubAgent)
{
    Made made;
    made.Claude(R"([{"type":"tool_use","id":"call","name":"Agent","input":{"description":"Look","prompt":"p"}}])");
    auto main = made.Path;
    auto folder = made.Folder / main.stem() / L"subagents";
    std::filesystem::create_directories(folder);
    std::ofstream(folder / L"agent-a.meta.json") << R"({"toolUseId":"other"})";
    std::ofstream(folder / L"agent-b.meta.json") << R"({"agentType":"Explore","toolUseId":"call"})";
    made.Path = folder / L"agent-b.jsonl";
    std::string side = R"(,"isSidechain":true)";
    made.User(R"("p")", side);
    made.Claude(R"([{"type":"text","text":"I will look."}])", side);
    made.Claude(R"([{"type":"tool_use","id":"t1","name":"Bash","input":{"command":"ls"}},{"type":"tool_use","id":"t2","name":"TodoWrite","input":{"todos":[]}}])", side);
    made.Result("t1", R"("a.cpp")", side);
    made.Claude(R"([{"type":"text","text":"Busy."}])", side + R"(,"error":"overloaded")");

    auto steps = Transcript::Steps(main.wstring(), L"call");
    CHECK_EQ(size_t{ 3 }, steps.size());
    for (auto const& step : steps) CHECK_EQ(std::wstring(L"call"), step.Parent);
    CHECK_EQ(std::wstring(L"I will look."), steps[0].Text);
    CHECK_EQ(std::wstring(L"a.cpp"), steps[1].Text);
    CHECK(steps[1].State == State::Done);
    CHECK(steps[2].Kind == Kind::Notice);
    // What it said last stands under the call too, with notes around it.
    Item call;
    call.Output = *Json::Parse(LR"({"content":[{"type":"text","text":"<tools-used-before-summary>Bash</tools-used-before-summary>\n"},{"type":"text","text":"I will look.\n"}]})");
    CHECK(Chat::IsAnswerOf(call, steps[0]));
    CHECK(!Chat::IsAnswerOf(call, steps[1]));
    CHECK(!Chat::IsAnswerOf(Item{}, steps[0]));
    // They are called the same each time they are read.
    CHECK_EQ(steps[0].Id, Transcript::Steps(main.wstring(), L"call")[0].Id);
    CHECK(Transcript::Steps(main.wstring(), L"none").empty());
    CHECK(Transcript::Steps((folder / L"agent-b.jsonl").wstring(), L"call").empty());
}

TEST(Describe_SearchOfASubAgentCountsItsText)
{
    // Inside a sub-agent there is only what the model read, and no list of files.
    auto right = [](wchar_t const* name, std::wstring text, wchar_t const* mode = nullptr)
    {
        auto item = Tool(name);
        item.Input.Set(L"pattern", L"answer");
        if (mode) item.Input.Set(L"output_mode", mode);
        item.Text = std::move(text);
        return Json::TextOf(Chat::Describe(item, Recording::English()), L"right");
    };
    CHECK_EQ(std::wstring(L"1 file"), right(L"Grep", L"Found 1 file\nsrc\\main.js"));
    CHECK_EQ(std::wstring(L"2 files"), right(L"Glob", L"C:\\a\\main.js\nC:\\a\\other.js\n(Results are truncated.)"));
    CHECK_EQ(std::wstring(L"0 files"), right(L"Grep", L"No files found"));
    CHECK_EQ(std::wstring(L"2 lines"), right(L"Grep", L"src\\main.js:1:answer\nsrc\\main.js:4:the answer", L"content"));
    CHECK_EQ(std::wstring(), right(L"Grep", L"src\\main.js:2\n\nFound 2 total occurrences across 1 file.", L"count"));
}
