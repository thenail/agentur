#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Chat/Words.h"
#include "Json.h"

/// How much of the PC the agents take (DESIGN.md section 8, "Resource use"),
/// from two readings of Windows' own figures. Native/Usage does the reading.
namespace Agentur::Core::Usage
{
    struct Process
    {
        unsigned long Id{ 0 };
        /// When it started; ids are used again.
        long long Began{ 0 };
        /// What the user knows it as; never its command line.
        std::wstring Program;
        /// Processor time since it started.
        double Seconds{ 0 };
        /// In bytes. Reserved is what a memory limit counts.
        double Memory{ 0 }, Reserved{ 0 };
        /// The percentage of each of the graphics card's engines.
        std::map<std::wstring, double> Engines;
        /// The one that started it; 0 when not known.
        unsigned long Parent{ 0 };
    };

    /// A command that an agent runs, in the foreground or the background.
    struct Command
    {
        /// The chat's item that stands for it.
        std::wstring Item;
        /// When it began, as Process::Began counts.
        long long Since{ 0 };
    };

    /// All that one conversation's agent runs, what else runs for a project,
    /// Agentur itself, or the rest of the PC.
    struct Group
    {
        /// The conversation; empty for the others.
        std::wstring Id;
        long long Project{ 0 };
        /// Which of the conversation's agents: one may have ended since.
        int Run{ 0 };
        /// Of the ended ones too; below 0 when only the processes tell.
        double Seconds{ -1 };
        std::vector<Process> Processes;
        /// All that is in no other group; the last one.
        bool Rest{ false };
        /// Of a conversation: the commands that run now.
        std::vector<Command> Commands;
    };

    struct Reading
    {
        /// Seconds, on a clock that never goes back.
        double At{ 0 };
        int Processors{ 1 };
        /// Whether Windows told about the graphics card.
        bool Gpu{ false };
        std::vector<Group> Groups;
        /// The processor time that all of the PC has taken; below 0 is not
        /// known.
        double Busy{ -1 };
    };

    /// Percent of the whole PC, and bytes. Below 0 is not known.
    struct Use
    {
        double Cpu{ -1 }, Memory{ 0 }, Reserved{ 0 }, Gpu{ -1 };
    };

    struct Program
    {
        /// Empty for those that have ended, which have no number, and for the
        /// others that are not worth a line each.
        std::wstring Name;
        int Count{ 0 };
        Use Takes;
    };

    struct Part
    {
        std::wstring Id;
        long long Project{ 0 };
        Use Takes;
        /// What takes the most CPU first; the others and the ended are last.
        std::vector<Program> Programs;
        /// Of a conversation: what each command that runs has started, by
        /// its item, which the chat shows while it runs (Group::Commands).
        std::map<std::wstring, Use> Steps;
    };

    struct Shares
    {
        std::vector<Part> Conversations;
        /// What the agents take, which the limits and the warnings are for.
        std::map<long long, Use> Projects;
        std::optional<Use> Own;
        /// What runs for a project though Agentur did not start it, and what a
        /// project takes with that.
        std::map<long long, Part> Outside;
        std::map<long long, Use> Whole;
        /// All else on the PC, with what takes the most.
        std::optional<Part> Rest;

        /// Each but the programs and the rest, by the name that its trail has.
        std::map<std::wstring, Use> Each() const;

        Json::Value ToJson() const;
        static Shares FromJson(Json::Value const& value);
    };

    /// Without an earlier reading, the CPU is not known.
    Shares Between(Reading const* before, Reading const& now);

    /// Whose each of the group's processes is: the index of its command in
    /// Group::Commands, or -1 for the agent's own and what ran before. A
    /// process that began since a command began and that the agent itself
    /// started is that of the last command to begin before it, and what it
    /// starts in turn is the same command's.
    std::vector<int> CommandsOf(Group const& group);

    /// The engine in the name of a "GPU Engine" counter, and whose it is:
    /// "pid_123_luid_0x0_0x1_phys_0_eng_3_engtype_3D".
    std::optional<std::pair<unsigned long, std::wstring>> EngineIn(std::wstring_view counter);

    /// The most that any of them is used, from 0 to 100.
    double Busiest(std::map<std::wstring, double> const& each);

    /// Which projects take so much that the left side says so: at two checks
    /// in a row, until two in a row are below. What a label says is how it
    /// is now, also on the way out.
    class Labels
    {
    public:
        void Check(Shares const& shares, double memoryOfPc);
        /// Between checks: the figures of the labels shown, which neither come
        /// nor go by it.
        void Refresh(Shares const& shares, double memoryOfPc);
        void Clear() { m_projects.clear(); }
        /// By project, as "8 GB" or "CPU 70 %".
        std::map<long long, std::wstring> Text() const;

    private:
        struct State
        {
            bool Shown{ false };
            int Other{ 0 }; // checks in a row that say otherwise
            /// The label is of memory, not of the CPU.
            bool Memory{ false };
            std::wstring Text;
        };
        static void Write(State& state, Use const& use);
        std::map<long long, State> m_projects;
    };

    std::wstring Percent(double value);
    /// "350 MB", "2.1 GB", "16 GB", as Windows writes numbers.
    std::wstring Bytes(double value);
    /// For a tooltip: "CPU 34 % · Memory 2.1 GB · GPU 0 %", as far as known.
    std::wstring Line(Use const& use, Chat::Say const& say);

    /// How hot the processor is, in degrees Celsius.
    struct Heat
    {
        std::vector<double> Cores;
        /// Of the hottest core, and the highest that it may have.
        double Hottest{ 0 }, Most{ 0 };
        double Percent() const { return Most > 0 ? 100 * Hottest / Most : -1; }
    };
    /// From what the program Core Temp shares with others, as described at
    /// alcpu.com/CoreTemp/developers.html. Windows tells of no core itself.
    std::optional<Heat> HeatIn(std::string_view shared);
}
