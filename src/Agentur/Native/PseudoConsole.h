#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "Native/Job.h"

namespace Agentur::Native
{
    /// A program in a console of its own that nobody sees (Windows'
    /// pseudo console, ConPTY): it takes keys and writes what a terminal shows,
    /// escapes and all. For the projects' terminals (DESIGN.md section 8,
    /// "Terminals").
    ///
    /// As ChildProcess: it and all that it starts are in a job that ends with
    /// this object, and from the Store's package it starts outside the package.
    /// The callbacks come on this object's own threads.
    class PseudoConsole
    {
    public:
        struct Options
        {
            /// A full path to an .exe, and what follows it on the command line.
            std::wstring Program, Arguments;
            std::wstring Folder;
            /// Added to this process's own environment.
            std::vector<std::pair<std::wstring, std::wstring>> Environment;
            /// The jobs that its own one is in, the outermost first.
            std::vector<std::shared_ptr<Job>> Within;
            short Columns{ 120 }, Rows{ 30 };
            /// What the console writes, UTF-8 with the escapes of a VT100 and after.
            std::function<void(std::string_view)> Output;
            /// The program has ended, and all that it wrote has come.
            std::function<void()> Closed;
        };

        explicit PseudoConsole(Options options);
        ~PseudoConsole();
        PseudoConsole(PseudoConsole const&) = delete;
        PseudoConsole& operator=(PseudoConsole const&) = delete;

        /// False when it could not be started; Error says why.
        bool Started() const { return m_process != nullptr; }
        DWORD Error() const { return m_error; }

        /// Keys as a terminal sends them, UTF-8. False once it is gone.
        bool Write(std::string_view bytes);
        void Resize(short columns, short rows);
        /// Starts another program in it, beside what runs there, and does not wait for it.
        bool Also(std::wstring const& program, std::wstring const& arguments);
        /// The exit code, once it has ended.
        std::optional<DWORD> Code() const;
        /// How many processes run in it, its program with them.
        size_t Processes() const { return m_job ? m_job->Processes().size() : 0; }

    private:
        void Read();
        void Watch();
        void Release();

        Options m_options;
        std::shared_ptr<Job> m_job;
        HPCON m_console{};
        HANDLE m_process{};
        HANDLE m_input{};
        HANDLE m_output{};
        DWORD m_error{ 0 };
        std::mutex m_lock;
        std::thread m_reader, m_watcher;
    };
}
