#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "Native/Job.h"

namespace Agentur::Native
{
    /// This process's environment with some variables set, in the form
    /// CreateProcess takes: name=value, each ended by a null, and one more.
    std::wstring EnvironmentWith(std::vector<std::pair<std::wstring, std::wstring>> const& added);

    /// A program the host runs and talks with line by line, unseen: an agent,
    /// or one of the small tools beside it.
    ///
    /// It and everything it starts are in a job that ends with this object,
    /// or with the host however that ends. From the Store's package it is
    /// started outside the package, so what an agent installs lands where
    /// other programs see it (DESIGN.md section 14).
    ///
    /// The callbacks come on this object's own reading threads.
    class ChildProcess
    {
    public:
        struct Options
        {
            /// A full path to an .exe. Never through a shell.
            std::wstring Program;
            std::vector<std::wstring> Arguments;
            /// Instead of Arguments, after the program: as it is, for cmd.exe,
            /// which reads quotes its own way.
            std::wstring Command;
            std::wstring Folder;
            /// Added to this process's own environment.
            std::vector<std::pair<std::wstring, std::wstring>> Environment;
            /// The jobs that its own one is in, the outermost first. Without
            /// them when Windows does not let it be.
            std::vector<std::shared_ptr<Job>> Within;
            /// Only for the probe that shows why the default is what it is.
            bool InsidePackage{ false };
            /// Its errors come with its output, in the order they were written.
            bool ErrorsAsOutput{ false };
            std::function<void(std::string_view)> Line;
            /// Instead of Line: as it comes, for what is not lines.
            std::function<void(std::string_view)> Raw;
            /// Its output has ended: it is gone, or soon will be.
            std::function<void()> Closed;
        };

        explicit ChildProcess(Options options);
        ~ChildProcess();

        ChildProcess(ChildProcess const&) = delete;
        ChildProcess& operator=(ChildProcess const&) = delete;

        /// False when it could not be started; Error says why.
        bool Started() const { return m_process != nullptr; }
        DWORD Error() const { return m_error; }
        DWORD Id() const { return m_id; }
        /// It could only be started outside the jobs in Within.
        bool Unlimited() const { return m_unlimited; }
        /// Whether a process is this one, or was started by it.
        bool Owns(DWORD process) const;
        /// All that it runs.
        std::shared_ptr<Job> const& In() const { return m_job; }

        /// Writes the line and a line ending. False once it is gone.
        bool Write(std::string_view line);

        /// No more input: how both agents are asked to finish.
        void CloseInput();

        /// The exit code, or nothing if it still runs after this long.
        std::optional<DWORD> Wait(DWORD milliseconds) const;

        /// The last it wrote to its error output, for an error message.
        std::string ErrorOutput() const;

    private:
        void ReadLines();
        void ReadErrors();

        Options m_options;
        std::shared_ptr<Job> m_job;
        HANDLE m_process{};
        HANDLE m_input{};
        HANDLE m_output{};
        HANDLE m_errors{};
        DWORD m_id{ 0 };
        DWORD m_error{ 0 };
        bool m_unlimited{ false };
        std::mutex m_inputLock;
        mutable std::mutex m_errorsLock;
        std::string m_errorOutput;
        std::thread m_lineReader;
        std::thread m_errorReader;
    };
}
