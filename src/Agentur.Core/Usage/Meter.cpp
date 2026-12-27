#include "pch.h"
#include "Usage/Meter.h"
#include <algorithm>
#include <cmath>

namespace Agentur::Core::Usage
{
    using Json::Value;

    namespace
    {
        constexpr double Giga = 1024.0 * 1024 * 1024;
        constexpr double MemoryPart = 0.25, CpuPart = 50;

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
        std::map<long long, Sum> projects;
        for (auto const& group : now.Groups)
        {
            Group const* earlier = nullptr;
            if (before)
                for (auto const& each : before->Groups)
                    if (each.Id == group.Id && each.Run == group.Run) earlier = &each;

            Sum total;
            std::map<std::wstring, std::pair<int, Sum>> programs;
            for (auto const& process : group.Processes)
            {
                // One that was not there has started since: all of its time is
                // from in between.
                double seconds = process.Seconds;
                if (earlier)
                    for (auto const& each : earlier->Processes)
                        if (each.Id == process.Id && each.Began == process.Began) seconds -= each.Seconds;
                seconds = (std::max)(seconds, 0.0);
                total.Add(process, seconds);
                auto& program = programs[process.Program];
                ++program.first;
                program.second.Add(process, seconds);
            }
            double ended = 0;
            if (group.Seconds >= 0)
            {
                auto whole = (std::max)(group.Seconds - (earlier ? earlier->Seconds : 0), 0.0);
                ended = (std::max)(whole - total.Seconds, 0.0);
                total.Seconds = whole;
            }
            if (group.Id.empty())
            {
                // It ran before too, though nobody asked what it took.
                shares.Own = total.Done(earlier ? all : 0, now.Gpu);
                continue;
            }

            Part part{ group.Id, group.Project, total.Done(all, now.Gpu) };
            for (auto const& [name, program] : programs) part.Programs.push_back({ name, program.first, program.second.Done(all, now.Gpu) });
            std::stable_sort(part.Programs.begin(), part.Programs.end(), [](auto const& a, auto const& b) { return a.Takes.Memory > b.Takes.Memory; });
            // Short ones, such as a compiler's, are gone before they are seen.
            if (all > 0 && ended * 100 / all >= 0.5) part.Programs.push_back({ L"", 0, { ended * 100 / all, 0, 0, -1 } });
            shares.Conversations.push_back(std::move(part));
            projects[group.Project].Add(total);
        }
        for (auto const& [id, sum] : projects) shares.Projects[id] = sum.Done(all, now.Gpu);
        return shares;
    }

    Value Shares::ToJson() const
    {
        auto value = Value::MakeObject();
        auto conversations = Value::MakeArray();
        for (auto const& part : Conversations)
        {
            auto each = Value::MakeObject();
            each.Set(L"id", part.Id);
            each.Set(L"project", static_cast<double>(part.Project));
            Write(each, part.Takes);
            auto programs = Value::MakeArray();
            for (auto const& program : part.Programs)
            {
                auto one = Value::MakeObject();
                one.Set(L"name", program.Name);
                one.Set(L"count", program.Count);
                Write(one, program.Takes);
                programs.Append(one);
            }
            each.Set(L"programs", programs);
            conversations.Append(each);
        }
        value.Set(L"conversations", conversations);
        auto projects = Value::MakeArray();
        for (auto const& [id, use] : Projects)
        {
            auto each = Value::MakeObject();
            each.Set(L"id", static_cast<double>(id));
            Write(each, use);
            projects.Append(each);
        }
        value.Set(L"projects", projects);
        if (Own)
        {
            auto own = Value::MakeObject();
            Write(own, *Own);
            value.Set(L"own", own);
        }
        return value;
    }

    Shares Shares::FromJson(Value const& value)
    {
        Shares shares;
        if (auto conversations = value.Find(L"conversations"))
            for (auto const& each : conversations->Items())
            {
                Part part{ Json::TextOf(each, L"id"), static_cast<long long>(Number(each, L"project")), Read(each) };
                if (auto programs = each.Find(L"programs"))
                    for (auto const& one : programs->Items()) part.Programs.push_back({ Json::TextOf(one, L"name"), static_cast<int>(Number(one, L"count")), Read(one) });
                shares.Conversations.push_back(std::move(part));
            }
        if (auto projects = value.Find(L"projects"))
            for (auto const& each : projects->Items()) shares.Projects[static_cast<long long>(Number(each, L"id"))] = Read(each);
        if (auto own = value.Find(L"own")) shares.Own = Read(*own);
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
            // The last that was too much stays until the label goes.
            if (much) state.Text = memory ? Bytes(std::round(use.Memory / Giga) * Giga) : L"CPU " + Percent(use.Cpu);
        }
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
