#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include "Others/Others.h"
#include "Todo/TodoServer.h"

// The to-do list for an agent (DESIGN.md section 8, "The to-do list"), or with --others
// what it is told of the conversations beside it (section 5, "Several in one
// folder"). Agentur has each agent start one of each, and they end when the
// agent closes their input. With --say it writes what is in the file to the console it
// was started in, a terminal of Agentur in which something runs, and ends.
//
//   agentur-todo [--project <folder>]
//   agentur-todo --say <file>
//   agentur-todo --others --data <Agentur's folder> --conversation <id> --folder <folder>

using namespace Agentur::Core;

namespace
{
    int Say(std::wstring const& path)
    {
        std::string bytes;
        {
            std::ifstream file(path.c_str(), std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(file), {});
        }
        DeleteFileW(path.c_str());
        auto text = Json::FromUtf8(bytes);
        auto screen = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (screen == INVALID_HANDLE_VALUE) return 1;
        // What runs there may have it otherwise, and gets it back.
        DWORD before = 0, written = 0;
        CONSOLE_SCREEN_BUFFER_INFO now{};
        GetConsoleMode(screen, &before);
        SetConsoleMode(screen, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        if (GetConsoleScreenBufferInfo(screen, &now) && now.dwCursorPosition.X > 0) text = L"\r\n" + text;
        bool ok = WriteConsoleW(screen, text.c_str(), static_cast<DWORD>(text.size()), &written, nullptr);
        SetConsoleMode(screen, before);
        CloseHandle(screen);
        return ok ? 0 : 1;
    }
}

int wmain(int count, wchar_t** arguments)
{
    wchar_t here[32768]{};
    GetCurrentDirectoryW(ARRAYSIZE(here), here);
    std::wstring project = here, data, conversation, folder = here;
    bool others = false;
    for (int i = 1; i < count; ++i)
    {
        std::wstring name = arguments[i];
        if (name == L"--others")
        {
            others = true;
            continue;
        }
        if (i + 1 >= count) break;
        std::wstring value = arguments[++i];
        if (name == L"--project") project = value;
        else if (name == L"--data") data = value;
        else if (name == L"--conversation") conversation = value;
        else if (name == L"--folder") folder = value;
    }
    if (count == 3 && std::wstring(arguments[1]) == L"--say") return Say(arguments[2]);
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    Todo::Server todo(project);
    Others::Server beside(data, conversation, folder);
    for (std::string line; std::getline(std::cin, line);)
    {
        if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        if (auto answer = others ? beside.Answer(line) : todo.Answer(line)) std::cout << *answer << '\n' << std::flush;
    }
    return 0;
}
