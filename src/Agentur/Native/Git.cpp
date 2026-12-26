#include "pch.h"
#include "Native/Git.h"
#include "Native/ChildProcess.h"
#include "Native/Tools.h"

namespace Agentur::Native::Git
{
    namespace
    {
        std::wstring const& Program()
        {
            static std::wstring const path = []
            {
                auto found = Tools::Find(L"git.exe", { LR"(%ProgramFiles%\Git\cmd)" });
                return found ? found->Path : std::wstring();
            }();
            return path;
        }

        HANDLE Stopping()
        {
            static HANDLE const event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            return event;
        }
    }

    bool Here() { return !Program().empty(); }

    void Stop() { SetEvent(Stopping()); }

    Output Run(std::wstring const& folder, std::vector<std::wstring> const& arguments, DWORD timeout, size_t most)
    {
        Output output;
        auto began = GetTickCount64();
        if (!Here() || WaitForSingleObject(Stopping(), 0) == WAIT_OBJECT_0) return output;
        winrt::handle closed{ CreateEventW(nullptr, TRUE, FALSE, nullptr) }, full{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
        std::mutex lock;
        ChildProcess::Options options;
        options.Program = Program();
        options.Folder = folder;
        options.Arguments = { L"-c", L"core.quotepath=off", L"-c", L"core.fsmonitor=false", L"-c", L"color.ui=false", L"-c", L"log.showSignature=false", L"-c", L"diff.relative=false", L"--no-pager" };
        options.Arguments.insert(options.Arguments.end(), arguments.begin(), arguments.end());
        // It takes no lock that an agent's own git may need, asks nothing,
        // and answers in English, which is read here.
        options.Environment = { { L"GIT_OPTIONAL_LOCKS", L"0" }, { L"GIT_TERMINAL_PROMPT", L"0" }, { L"LC_ALL", L"C.UTF-8" } };
        options.Raw = [&](std::string_view text)
        {
            std::scoped_lock hold(lock);
            auto room = most - output.Text.size();
            output.Text.append(text.substr(0, room));
            if (text.size() <= room) return;
            output.Cut = true;
            SetEvent(full.get());
        };
        options.Closed = [&] { SetEvent(closed.get()); };
        {
            ChildProcess git(std::move(options));
            if (!git.Started()) return output;
            git.CloseInput();
            HANDLE events[]{ closed.get(), full.get(), Stopping() };
            auto which = WaitForMultipleObjects(3, events, FALSE, timeout);
            if (which == WAIT_OBJECT_0) output.Ok = git.Wait(2'000) == std::optional<DWORD>(0);
            else output.Ok = which == WAIT_OBJECT_0 + 1;
            output.Error = git.ErrorOutput();
        }
        output.Took = GetTickCount64() - began;
        return output;
    }
}
