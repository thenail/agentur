#pragma once

#include "Usage/Meter.h"

#include <optional>
#include <string>
#include <vector>

namespace Agentur::Native
{
    /// How busy the whole PC is, for the rings in the title bar. Only one
    /// thread at a time.
    class PcMeter
    {
    public:
        /// Percent; below 0 is not known. MemoryUsed is in bytes.
        struct Reading
        {
            double Cpu{ -1 }, Memory{ -1 }, MemoryUsed{ 0 }, Gpu{ -1 };
            /// How full each of the PC's own drives is, the one with Windows
            /// first.
            struct Drive
            {
                std::wstring Name; // "C:"
                double Percent{ 0 }, Used{ 0 }, Size{ 0 };
            };
            std::vector<Drive> Drives;
            /// Only while Core Temp runs.
            std::optional<Core::Usage::Heat> Heat;
            /// Core Temp, when it is wanted and installed but does not run.
            std::wstring HeatProgram;
        };

        PcMeter() = default;
        ~PcMeter();
        PcMeter(PcMeter const&) = delete;
        PcMeter& operator=(PcMeter const&) = delete;

        /// Since the reading before; the first knows only the memory.
        Reading Read(bool heat);

    private:
        long long m_idle{ 0 }, m_all{ 0 };
        void* m_query{};
        void* m_gpu{};
    };

    /// Starts Core Temp. Windows asks the user first, since it is to run as
    /// administrator; back when that is answered.
    bool StartHeat(std::wstring const& program);
}
