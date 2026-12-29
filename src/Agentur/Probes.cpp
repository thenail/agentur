#include "pch.h"
#include "Probes.h"
#include "Agents/Agent.h"
#include "Agents/Claude/Control.h"
#include "Native/ChildProcess.h"
#include "Native/Shell.h"
#include "Native/Tools.h"
#include "Link.h"
#include "Programs.h"
#include "Trace.h"

namespace Agentur::Probes
{
    namespace
    {
        namespace Control = Core::Agents::Claude::Control;

        void Write(std::wstring const& text)
        {
            auto path = Native::Shell::LogDirectory() + L"probe.txt";
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return;
            auto bytes = Core::Json::ToUtf8(text);
            DWORD written = 0;
            WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
            CloseHandle(file);
        }
    }

    int RunAgentsProbe()
    {
        std::wstring report;
        auto line = [&report](std::wstring const& text) { report += text + L"\r\n"; };
        auto took = [](double since) { return std::to_wstring(static_cast<int>(Trace::NowMs() - since)) + L" ms"; };

        auto start = Trace::NowMs();
        for (auto const& agent : Core::Agents::All())
        {
            if (agent.Id == L"claude") continue;
            start = Trace::NowMs();
            auto found = Native::Tools::Find(agent.Program, agent.Folders);
            line(agent.Id + L": " + (found ? found->Version + L"  " + found->Path : L"not found") + L"  (" + took(start) + L")");
        }

        start = Trace::NowMs();
        auto claude = Native::Tools::Find(Core::Agents::Of(L"claude").Program, Core::Agents::Of(L"claude").Folders);
        line(L"claude: " + (claude ? claude->Version + L"  " + claude->Path : L"not found") + L"  (" + took(start) + L")");

        bool ok = !claude;
        if (claude)
        {
            std::mutex lock;
            std::condition_variable changed;
            std::optional<Control::Session> session;
            bool closed = false;

            wchar_t folder[MAX_PATH]{};
            GetTempPathW(MAX_PATH, folder);
            Native::ChildProcess::Options options;
            options.Program = claude->Path;
            options.Arguments = Control::Arguments(L"manual");
            options.Arguments.push_back(L"--no-session-persistence");
            options.Folder = folder;
            options.Line = [&](std::string_view text)
            {
                auto answer = Control::ParseInitialized(text, L"probe");
                std::lock_guard guard(lock);
                if (answer) session = std::move(answer);
                changed.notify_all();
            };
            options.Closed = [&]
            {
                std::lock_guard guard(lock);
                closed = true;
                changed.notify_all();
            };

            start = Trace::NowMs();
            Native::ChildProcess process(std::move(options));
            process.Write(Control::Initialize(L"probe"));
            {
                std::unique_lock guard(lock);
                changed.wait_for(guard, std::chrono::seconds(45), [&] { return session || closed; });
                ok = session.has_value();
                if (session)
                    line(L"handshake: " + session->Version + L", mode " + session->PermissionMode + L", " +
                         std::to_wstring(session->Models.size()) + L" models, " + std::to_wstring(session->Commands.size()) +
                         L" commands, remote control " + (session->RemoteAvailable ? L"available" : L"not available") +
                         L"  (" + took(start) + L")");
                else
                    line(L"handshake: no answer  (" + took(start) + L")");
            }

            start = Trace::NowMs();
            process.CloseInput();
            auto code = process.Wait(10'000);
            line(L"exit: " + (code ? std::to_wstring(*code) : L"still running, ended") + L"  (" + took(start) + L")");
        }

        Write(report);
        return ok ? 0 : 1;
    }

    namespace
    {
        // Four chats, twenty updates a second each, for five seconds, with
        // 4 KB of text; then as many as Link will take.
        constexpr int Chats = 4, PerSecond = 20, Seconds = 5, Burst = 2000;
        constexpr int Paced = Chats * PerSecond * Seconds;

        Link::Message MakeUpdate(int number, std::wstring const& text)
        {
            auto message = Link::Make(L"probe");
            message.Set(L"n", number);
            message.Set(L"text", text);
            message.Set(L"at", Trace::NowMs());
            return message;
        }
    }

    int RunLinkSender(std::wstring const& target)
    {
        auto window = reinterpret_cast<HWND>(static_cast<UINT_PTR>(_wcstoui64(target.c_str(), nullptr, 10)));
        std::wstring const text(4096, L'x');
        Link::Endpoint link(L"Agentur.ProbeSender", nullptr);
        for (int i = 0; i < Paced; i += Chats)
        {
            for (int chat = 0; chat < Chats; ++chat) link.Post(window, MakeUpdate(i + chat, text));
            Sleep(1000 / PerSecond);
        }
        for (int i = 0; i < Burst; ++i) link.Post(window, MakeUpdate(Paced + i, text));
        return 0;
    }

    int RunLinkProbe()
    {
        std::vector<double> paced;
        double burstStart = 0;
        int next = 0;
        bool ordered = true;
        Link::Endpoint link(L"Agentur.ProbeReceiver", [&](Link::Message const& message)
        {
            auto number = message.Find(L"n")->AsInt().value_or(-1);
            auto late = Trace::NowMs() - message.Find(L"at")->AsNumber().value_or(0);
            ordered = ordered && number == next++;
            if (number < Paced) paced.push_back(late);
            else if (number == Paced) burstStart = Trace::NowMs();
            if (number == Paced + Burst - 1) PostQuitMessage(0);
        });

        auto exe = Native::Shell::ExecutablePath();
        auto command = Core::Process::CommandLine(
            exe, { L"--probe-link=" + std::to_wstring(reinterpret_cast<UINT_PTR>(link.Hwnd())) });
        STARTUPINFOW startup{ sizeof(startup) };
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
            return 1;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);

        SetTimer(link.Hwnd(), 1, 40'000, [](HWND, UINT, UINT_PTR, DWORD) { PostQuitMessage(1); });
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0)) DispatchMessageW(&msg);
        auto burst = Trace::NowMs() - burstStart;

        if (paced.empty()) return 1;
        std::sort(paced.begin(), paced.end());
        wchar_t report[400];
        swprintf_s(report, L"link: %d of %d messages, in order: %s\r\npaced (%d chats, %d a second each, 4 KB): median %.2f ms, "
                           L"99%% %.2f ms, worst %.2f ms\r\nburst: %.0f messages a second\r\n",
                   next, Paced + Burst, ordered ? L"yes" : L"no", Chats, PerSecond, paced[paced.size() / 2],
                   paced[paced.size() * 99 / 100], paced.back(), Burst * 1000.0 / burst);
        Write(report);
        return msg.wParam == 0 && ordered ? 0 : 1;
    }

    int RunAppDataProbe()
    {
        std::wstring report = Native::Shell::IsPackaged() ? L"packaged: yes\r\n" : L"packaged: no\r\n";
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        for (bool inside : { true, false })
        {
            std::wstring name = inside ? L"inside" : L"outside";
            Native::ChildProcess::Options options;
            options.Program = std::wstring(system) + L"\\cmd.exe";
            // The second cmd is what the first starts, as npm is an agent's.
            options.Arguments = { L"/d", L"/c", L"echo 1>%LOCALAPPDATA%\\agentur-probe-" + name + L"-child.txt&cmd /d /c echo "
                                  L"1^>%LOCALAPPDATA%\\agentur-probe-" + name + L"-grandchild.txt" };
            options.Folder = system;
            options.InsidePackage = inside;
            Native::ChildProcess process(std::move(options));
            auto code = process.Wait(15'000);
            report += name + L": " + (code ? L"exit " + std::to_wstring(*code) : L"error " + std::to_wstring(process.Error())) + L"\r\n";
        }
        Write(report);
        return 0;
    }
}
