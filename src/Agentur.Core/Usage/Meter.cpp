#include "pch.h"
#include "Usage/Meter.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace Agentur::Core::Usage
{
    using Json::Value;

    namespace
    {
        constexpr double Giga = 1024.0 * 1024 * 1024;
        constexpr double MemoryPart = 0.25, CpuPart = 50;
        /// Of the rest of the PC, so many by CPU and so many by memory.
        constexpr size_t Listed = 6;

        double Number(Value const& object, wchar_t const* name, double otherwise = 0)
        {
            auto value = object.Find(name);
            return value ? value->AsNumber().value_or(otherwise) : otherwise;
        }

        /// The busiest one counts.
        double Busiest(std::map<std::wstring, double> const& engines)
        {
            double most = 0;
            for (auto const& [name, percent] : engines) most = (std::max)(most, percent);
            return (std::min)(most, 100.0);
        }

        /// Adds up processes, whose engines cannot be added until the end.
        struct Sum
        {
            double Seconds{ 0 };
            Use Takes;
            std::map<std::wstring, double> Engines;

            void Add(Process const& process, double seconds)
            {
                Seconds += seconds;
                Takes.Memory += process.Memory;
                Takes.Reserved += process.Reserved;
                for (auto const& [name, percent] : process.Engines) Engines[name] += percent;
            }
            void Add(Sum const& other)
            {
                Seconds += other.Seconds;
                Takes.Memory += other.Takes.Memory;
                Takes.Reserved += other.Takes.Reserved;
                for (auto const& [name, percent] : other.Engines) Engines[name] += percent;
            }
            /// all: the processor time there was; 0 when that is not known.
            Use Done(double all, bool gpu) const
            {
                auto use = Takes;
                use.Cpu = all > 0 ? std::clamp(Seconds * 100 / all, 0.0, 100.0) : -1;
                use.Gpu = gpu ? Busiest(Engines) : -1;
                return use;
            }
        };

        void Write(Value& to, Use const& use)
        {
            to.Set(L"cpu", use.Cpu);
            to.Set(L"memory", use.Memory);
            to.Set(L"reserved", use.Reserved);
            to.Set(L"gpu", use.Gpu);
        }
        Use Read(Value const& from) { return { Number(from, L"cpu", -1), Number(from, L"memory"), Number(from, L"reserved"), Number(from, L"gpu", -1) }; }

        Value WritePart(Part const& part)
        {
            auto value = Value::MakeObject();
            value.Set(L"id", part.Id);
            value.Set(L"project", static_cast<double>(part.Project));
            Write(value, part.Takes);
            auto programs = Value::MakeArray();
            for (auto const& program : part.Programs)
            {
                auto one = Value::MakeObject();
                one.Set(L"name", program.Name);
                one.Set(L"count", program.Count);
                Write(one, program.Takes);
                programs.Append(one);
            }
            value.Set(L"programs", programs);
            if (!part.Steps.empty())
            {
                auto steps = Value::MakeArray();
                for (auto const& [item, use] : part.Steps)
                {
                    auto one = Value::MakeObject();
                    one.Set(L"item", item);
                    Write(one, use);
                    steps.Append(one);
                }
                value.Set(L"steps", steps);
            }
            return value;
        }
        Part ReadPart(Value const& value)
        {
            Part part{ Json::TextOf(value, L"id"), static_cast<long long>(Number(value, L"project")), Read(value) };
            if (auto programs = value.Find(L"programs"))
                for (auto const& one : programs->Items()) part.Programs.push_back({ Json::TextOf(one, L"name"), static_cast<int>(Number(one, L"count")), Read(one) });
            if (auto steps = value.Find(L"steps"))
                for (auto const& one : steps->Items()) part.Steps[Json::TextOf(one, L"item")] = Read(one);
            return part;
        }
        Value WriteEach(std::map<long long, Use> const& projects)
        {
            auto all = Value::MakeArray();
            for (auto const& [id, use] : projects)
            {
                auto each = Value::MakeObject();
                each.Set(L"id", static_cast<double>(id));
                Write(each, use);
                all.Append(each);
            }
            return all;
        }
        std::map<long long, Use> ReadEach(Value const* all)
        {
            std::map<long long, Use> projects;
            if (all)
                for (auto const& each : all->Items()) projects[static_cast<long long>(Number(each, L"id"))] = Read(each);
            return projects;
        }

        std::wstring Written(double value, int decimals)
        {
            auto plain = std::to_wstring(static_cast<long long>(std::round(value * (decimals ? 10 : 1))));
            if (!decimals) return plain;
            if (plain.size() < 2) plain.insert(0, L"0");
            wchar_t point[4]{};
            GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, point, 4);
            return plain.insert(plain.size() - 1, point);
        }
    }

    Shares Between(Reading const* before, Reading const& now)
    {
        Shares shares;
        double all = before ? (now.At - before->At) * now.Processors : 0;
        // What each had taken, wherever it was counted then.
        std::map<std::pair<unsigned long, long long>, double> had;
        bool wide = false;
        if (before)
            for (auto const& group : before->Groups)
            {
                wide = wide || group.Rest;
                for (auto const& process : group.Processes) had[{ process.Id, process.Began }] = process.Seconds;
            }

        std::map<long long, Sum> projects, whole;
        double counted = 0;
        for (auto const& group : now.Groups)
        {
            Group const* earlier = nullptr;
            bool outside = group.Id.empty() && group.Project, own = group.Id.empty() && !group.Project && !group.Rest;
            if (before)
                for (auto const& each : before->Groups)
                    if (each.Id == group.Id && each.Project == group.Project && each.Run == group.Run && each.Rest == group.Rest) earlier = &each;
            // These ran before too, though nobody asked what they took.
            double time = (own && !earlier) || ((outside || group.Rest) && !wide) ? 0 : all;

            Sum total;
            std::map<std::wstring, std::pair<int, Sum>> programs;
            for (auto const& process : group.Processes)
            {
                // One that was not there has started since: all of its time is
                // from in between.
                double seconds = process.Seconds;
                if (auto then = had.find({ process.Id, process.Began }); then != had.end()) seconds -= then->second;
                seconds = (std::max)(seconds, 0.0);
                total.Add(process, seconds);
                auto& program = programs[process.Program];
                ++program.first;
                program.second.Add(process, seconds);
            }
            double ended = 0, altogether = -1;
            if (group.Rest && wide && now.Busy >= 0 && before->Busy >= 0) altogether = now.Busy - before->Busy - counted;
            else if (group.Seconds >= 0) altogether = (std::max)(group.Seconds - (earlier ? earlier->Seconds : 0), 0.0);
            // What the PC took is read at another moment than the programs.
            if (group.Rest) altogether = (std::max)(altogether, total.Seconds);
            if (altogether >= 0)
            {
                ended = (std::max)(altogether - total.Seconds, 0.0);
                total.Seconds = altogether;
            }
            counted += total.Seconds;
            if (own)
            {
                shares.Own = total.Done(time, now.Gpu);
                continue;
            }

            Part part{ group.Id, group.Project, total.Done(time, now.Gpu) };
            if (!group.Commands.empty())
            {
                auto whose = CommandsOf(group);
                std::vector<Sum> steps(group.Commands.size());
                std::vector<bool> started(group.Commands.size());
                double older = 0, theirs = 0;
                for (size_t i = 0; i < group.Processes.size(); ++i)
                {
                    auto const& process = group.Processes[i];
                    double seconds = process.Seconds;
                    if (auto then = had.find({ process.Id, process.Began }); then != had.end()) seconds -= then->second;
                    seconds = (std::max)(seconds, 0.0);
                    if (whose[i] < 0)
                    {
                        older += seconds;
                        continue;
                    }
                    steps[whose[i]].Add(process, seconds);
                    started[whose[i]] = true;
                    theirs += seconds;
                }
                // Short ones, such as a compiler's, are gone before they are
                // seen, but the job has counted them: all of its time that the
                // processes do not account for. Most likely they were the
                // busiest command's, or with none busy the newest's.
                if (earlier && group.Seconds >= 0 && earlier->Seconds >= 0)
                    if (double ended = group.Seconds - earlier->Seconds - older - theirs; ended > 0)
                    {
                        size_t to = 0;
                        for (size_t c = 1; c < steps.size(); ++c)
                            if (steps[c].Seconds > steps[to].Seconds || (steps[c].Seconds == steps[to].Seconds && group.Commands[c].Since >= group.Commands[to].Since)) to = c;
                        steps[to].Seconds += ended;
                    }
                for (size_t c = 0; c < steps.size(); ++c)
                    if (started[c] || steps[c].Seconds > 0) part.Steps[group.Commands[c].Item] = steps[c].Done(time, now.Gpu);
            }
            std::set<std::wstring> listed;
            if (group.Rest)
                for (bool memory : { false, true })
                {
                    std::vector<std::pair<double, std::wstring>> most;
                    for (auto const& [name, program] : programs) most.emplace_back(memory ? program.second.Takes.Memory : program.second.Seconds, name);
                    std::sort(most.rbegin(), most.rend());
                    for (size_t i = 0; i < most.size() && i < Listed; ++i) listed.insert(most[i].second);
                }
            std::pair<int, Sum> others;
            for (auto const& [name, program] : programs)
            {
                if (!group.Rest || listed.contains(name))
                {
                    part.Programs.push_back({ name, program.first, program.second.Done(time, now.Gpu) });
                    continue;
                }
                others.first += program.first;
                others.second.Add(program.second);
            }
            // By the percentage as it is shown, so that those with the same do
            // not change places at each reading.
            std::stable_sort(part.Programs.begin(), part.Programs.end(), [](auto const& a, auto const& b)
            {
                auto one = std::round(a.Takes.Cpu), other = std::round(b.Takes.Cpu);
                return one != other ? one > other : a.Takes.Memory > b.Takes.Memory;
            });
            if (others.first) part.Programs.push_back({ L"", others.first, others.second.Done(time, now.Gpu) });
            // Short ones, such as a compiler's, are gone before they are seen.
            if (time > 0 && ended * 100 / time >= 0.5) part.Programs.push_back({ L"", 0, { ended * 100 / time, 0, 0, -1 } });
            if (group.Rest)
            {
                shares.Rest = std::move(part);
                continue;
            }
            whole[group.Project].Add(total);
            if (outside)
            {
                shares.Outside[group.Project] = std::move(part);
                continue;
            }
            shares.Conversations.push_back(std::move(part));
            projects[group.Project].Add(total);
        }
        for (auto const& [id, sum] : projects) shares.Projects[id] = sum.Done(all, now.Gpu);
        for (auto const& [id, sum] : whole) shares.Whole[id] = sum.Done(shares.Outside.contains(id) && !wide ? 0 : all, now.Gpu);
        return shares;
    }

    std::vector<int> CommandsOf(Group const& group)
    {
        auto const& all = group.Processes;
        std::vector<int> whose(all.size(), -1);
        if (group.Commands.empty()) return whose;
        long long first = group.Commands.front().Since;
        for (auto const& command : group.Commands) first = (std::min)(first, command.Since);
        std::map<unsigned long, size_t> at;
        for (size_t i = 0; i < all.size(); ++i) at[all[i].Id] = i;
        for (size_t i = 0; i < all.size(); ++i)
        {
            // Up to the one that the agent started, or whose parent has ended.
            // A parent that began later is another with the same number, and
            // a chain longer than all of them goes round.
            size_t root = i;
            for (size_t steps = 0; steps < all.size(); ++steps)
            {
                auto parent = all[root].Parent ? at.find(all[root].Parent) : at.end();
                if (parent == at.end() || parent->second == root) break;
                auto const& above = all[parent->second];
                if (above.Began < first || above.Began > all[root].Began) break;
                root = parent->second;
            }
            auto began = all[root].Began;
            for (size_t c = 0; c < group.Commands.size(); ++c)
                if (auto since = group.Commands[c].Since; since <= began && (whose[i] < 0 || since >= group.Commands[whose[i]].Since)) whose[i] = static_cast<int>(c);
        }
        return whose;
    }

    std::map<std::wstring, Use> Shares::Each() const
    {
        std::map<std::wstring, Use> each;
        for (auto const& [id, use] : Whole) each[L"project:" + std::to_wstring(id)] = use;
        for (auto const& [id, part] : Outside) each[L"outside:" + std::to_wstring(id)] = part.Takes;
        for (auto const& part : Conversations) each[L"conversation:" + part.Id] = part.Takes;
        if (Own) each[L"own"] = *Own;
        return each;
    }

    Value Shares::ToJson() const
    {
        auto value = Value::MakeObject();
        auto conversations = Value::MakeArray(), outside = Value::MakeArray();
        for (auto const& part : Conversations) conversations.Append(WritePart(part));
        for (auto const& [id, part] : Outside) outside.Append(WritePart(part));
        value.Set(L"conversations", conversations);
        value.Set(L"outside", outside);
        value.Set(L"projects", WriteEach(Projects));
        value.Set(L"whole", WriteEach(Whole));
        if (Own)
        {
            auto own = Value::MakeObject();
            Write(own, *Own);
            value.Set(L"own", own);
        }
        if (Rest) value.Set(L"rest", WritePart(*Rest));
        return value;
    }

    Shares Shares::FromJson(Value const& value)
    {
        Shares shares;
        if (auto conversations = value.Find(L"conversations"))
            for (auto const& each : conversations->Items()) shares.Conversations.push_back(ReadPart(each));
        if (auto outside = value.Find(L"outside"))
            for (auto const& each : outside->Items())
            {
                auto part = ReadPart(each);
                shares.Outside[part.Project] = std::move(part);
            }
        shares.Projects = ReadEach(value.Find(L"projects"));
        shares.Whole = ReadEach(value.Find(L"whole"));
        if (auto own = value.Find(L"own")) shares.Own = Read(*own);
        if (auto rest = value.Find(L"rest")) shares.Rest = ReadPart(*rest);
        return shares;
    }

    std::optional<std::pair<unsigned long, std::wstring>> EngineIn(std::wstring_view counter)
    {
        if (!counter.starts_with(L"pid_")) return std::nullopt;
        auto rest = counter.substr(4);
        auto end = rest.find(L'_');
        if (!end || end == std::wstring_view::npos) return std::nullopt;
        unsigned long id = 0;
        for (auto c : rest.substr(0, end))
        {
            if (c < L'0' || c > L'9') return std::nullopt;
            id = id * 10 + (c - L'0');
        }
        rest = rest.substr(end + 1);
        // Which kind of engine it is does not matter.
        return std::pair{ id, std::wstring(rest.substr(0, rest.find(L"_engtype"))) };
    }

    void Labels::Check(Shares const& shares, double memoryOfPc)
    {
        std::erase_if(m_projects, [&](auto const& each) { return !shares.Projects.contains(each.first); });
        for (auto const& [id, use] : shares.Projects)
        {
            auto& state = m_projects[id];
            bool memory = memoryOfPc > 0 && use.Memory > memoryOfPc * MemoryPart, much = memory || use.Cpu > CpuPart;
            state.Other = much == state.Shown ? 0 : state.Other + 1;
            if (state.Other == 2)
            {
                state.Shown = much;
                state.Other = 0;
            }
            if (much) state.Memory = memory;
            Write(state, use);
        }
    }

    void Labels::Refresh(Shares const& shares, double memoryOfPc)
    {
        for (auto& [id, state] : m_projects)
        {
            auto use = shares.Projects.find(id);
            if (!state.Shown || use == shares.Projects.end()) continue;
            // What is too much now says so; else what was, as it is now.
            if (memoryOfPc > 0 && use->second.Memory > memoryOfPc * MemoryPart) state.Memory = true;
            else if (use->second.Cpu > CpuPart) state.Memory = false;
            Write(state, use->second);
        }
    }

    void Labels::Write(State& state, Use const& use)
    {
        // Without an earlier reading the CPU is not known: it stays as it was.
        if (state.Memory) state.Text = Bytes(use.Memory < Giga ? use.Memory : std::round(use.Memory / Giga) * Giga);
        else if (use.Cpu >= 0) state.Text = L"CPU " + Percent(use.Cpu);
    }

    std::map<long long, std::wstring> Labels::Text() const
    {
        std::map<long long, std::wstring> texts;
        for (auto const& [id, state] : m_projects)
            if (state.Shown) texts[id] = state.Text;
        return texts;
    }

    std::wstring Percent(double value) { return value < 0 ? L"\x2014" : Written(value, 0) + L"\x00A0%"; }

    std::wstring Bytes(double value)
    {
        if (value < Giga * 0.9995) return Written(value / (1024 * 1024), 0) + L"\x00A0MB";
        auto giga = value / Giga;
        return Written(giga, giga < 9.95 && std::abs(giga - std::round(giga)) >= 0.05 ? 1 : 0) + L"\x00A0GB";
    }

    double Busiest(std::map<std::wstring, double> const& each)
    {
        double most = 0;
        for (auto const& [name, value] : each) most = (std::max)(most, value);
        return (std::min)(most, 100.0);
    }

    std::wstring Line(Use const& use, Chat::Say const& say)
    {
        std::wstring line;
        auto add = [&](std::wstring const& text) { line += (line.empty() ? L"" : L" \x00B7 ") + text; };
        if (use.Cpu >= 0) add(L"CPU " + Percent(use.Cpu));
        add(say(L"UseMemory", { Bytes(use.Memory) }));
        if (use.Gpu >= 0) add(L"GPU " + Percent(use.Gpu));
        return line;
    }

    std::optional<Heat> HeatIn(std::string_view shared)
    {
        // Load[256], TjMax[128], cores, processors, Temp[256], four figures,
        // the name[100], and then two flags.
        constexpr size_t Most = 256 * 4, Count = Most + 128 * 4, Degrees = Count + 8, Flags = Degrees + 256 * 4 + 16 + 100;
        if (shared.size() < Flags + 2) return std::nullopt;
        auto number = [&](size_t at) { unsigned value; memcpy(&value, shared.data() + at, 4); return value; };
        auto cores = number(Count), processors = number(Count + 4);
        if (!cores || !processors || processors > 128 || cores > 256 / processors) return std::nullopt;
        bool fahrenheit = shared[Flags] != 0, below = shared[Flags + 1] != 0;
        Heat heat;
        for (unsigned i = 0; i < cores * processors; ++i)
        {
            float value;
            memcpy(&value, shared.data() + Degrees + 4 * i, 4);
            double most = number(Most + 4 * (i / cores)), degrees = value;
            if (fahrenheit) degrees = (below ? degrees : degrees - 32) * 5 / 9;
            if (below) degrees = most - degrees;
            // It has not measured yet, or it is something else that is there.
            if (!(degrees > 0 && degrees < 200) || most < 40 || most > 200) return std::nullopt;
            heat.Cores.push_back(degrees);
            if (heat.Most > 0 && degrees / most <= heat.Hottest / heat.Most) continue;
            heat.Hottest = degrees;
            heat.Most = most;
        }
        return heat;
    }
}
