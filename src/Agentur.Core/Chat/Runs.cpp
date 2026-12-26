#include "pch.h"
#include "Chat/Runs.h"
#include <algorithm>
#include <cwctype>

namespace Agentur::Core::Chat
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        enum class Sort { None, Command, Read, Search, Web };

        Sort SortOf(Item const& item)
        {
            if (item.Kind != Kind::Activity) return Sort::None;
            auto const& name = item.Name;
            if (name == L"Bash" || name == L"PowerShell") return Sort::Command;
            if (name == L"Read") return Sort::Read;
            if (name == L"Grep" || name == L"Glob") return Sort::Search;
            if (name == L"WebSearch" || name == L"WebFetch") return Sort::Web;
            return Sort::None;
        }

        /// Goes along in a run without being counted.
        bool Follows(Item const& item)
        {
            if (item.Kind == Kind::Thinking) return true;
            return item.Kind == Kind::Request && item.State != State::Open && item.Name != L"AskUserQuestion" && item.Name != L"ExitPlanMode" &&
                   item.Name != L"elicitation";
        }

        struct Counted
        {
            Sort Of;
            std::set<std::wstring> Each;
        };

        Run Make(std::vector<Item const*> const& members, std::wstring const& id, Setting const& setting)
        {
            auto const& say = setting.Say;
            Run run;
            run.Id = L"run:" + id;
            std::vector<Counted> counts;
            Item const* running = nullptr;
            int failed = 0;
            for (auto item : members)
            {
                run.Members.push_back(item->Id);
                auto sort = SortOf(*item);
                if (sort == Sort::None) continue;
                auto count = std::find_if(counts.begin(), counts.end(), [&](auto const& c) { return c.Of == sort; });
                if (count == counts.end()) count = counts.insert(counts.end(), { sort, {} });
                auto file = sort == Sort::Read ? TextOf(item->Input, L"file_path") : L"";
                count->Each.insert(file.empty() ? item->Id : file);
                if (item->State == State::Running) running = item;
                failed += item->State == State::Failed || item->State == State::Denied;
            }
            if (failed) run.Failed = say(L"SumFailed", { std::to_wstring(failed) });
            if (running)
            {
                auto view = Describe(*running, setting);
                run.Running = true;
                run.Line = TextOf(view, L"line");
                run.Icon = TextOf(view, L"icon");
                return run;
            }
            for (auto const& [sort, each] : counts)
            {
                bool one = each.size() == 1;
                auto key = sort == Sort::Command ? (one ? L"SumCommandOne" : L"SumCommandMany")
                           : sort == Sort::Read  ? (one ? L"SumReadOne" : L"SumReadMany")
                           : sort == Sort::Search ? (one ? L"SumSearchOne" : L"SumSearchMany")
                                                  : (one ? L"SumWebOne" : L"SumWebMany");
                run.Line += (run.Line.empty() ? L"" : L", ") + say(key, { std::to_wstring(each.size()) });
            }
            run.Line[0] = static_cast<wchar_t>(std::towupper(run.Line[0]));
            constexpr wchar_t const* icons[]{ L"tool", L"command", L"read", L"search", L"web" };
            run.Icon = icons[static_cast<int>(counts.front().Of)];
            return run;
        }
    }

    Value Run::ToJson() const
    {
        auto value = Value::MakeObject();
        value.Set(L"id", Id);
        auto members = Value::MakeArray();
        for (auto const& member : Members) members.Append(member);
        value.Set(L"members", members);
        value.Set(L"line", Line);
        value.Set(L"failed", Failed);
        value.Set(L"icon", Icon);
        value.Set(L"running", Running);
        return value;
    }

    std::vector<Run> RunsIn(std::vector<Item const*> const& items, Setting const& setting)
    {
        if (setting.Details) return {};
        struct Growing
        {
            std::vector<Item const*> Members;
            /// Up to and with the last one that counts.
            size_t Whole{ 0 };
            int Counted{ 0 };
        };
        std::map<std::wstring, Growing> growing; // by the sub-agent they are in
        std::vector<Run> runs;
        auto end = [&](Growing& run)
        {
            if (run.Counted > 1)
            {
                run.Members.resize(run.Whole);
                runs.push_back(Make(run.Members, run.Members.front()->Id, setting));
            }
            run = {};
        };
        for (auto item : items)
        {
            if (item->Removed || item->Kind == Kind::Todo) continue;
            auto& run = growing[item->Parent];
            if (SortOf(*item) != Sort::None)
            {
                run.Members.push_back(item);
                run.Whole = run.Members.size();
                ++run.Counted;
            }
            else if (Follows(*item))
            {
                if (!run.Counted) continue;
                run.Members.push_back(item);
                // Permission is given to a command before it; a thought is
                // about what comes next.
                if (item->Kind == Kind::Request) run.Whole = run.Members.size();
            }
            else end(run);
        }
        for (auto& [parent, run] : growing) end(run);
        return runs;
    }
}
