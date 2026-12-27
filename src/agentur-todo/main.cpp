#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <iostream>
#include <string>
#include "Todo/TodoServer.h"

// The to-do list for an agent (DESIGN.md section 8, "Todo"). Agentur has each agent start
// one, and it ends when the agent closes its input.
//
//   agentur-todo [--project <folder>]

using namespace Agentur::Core;

int wmain(int count, wchar_t** arguments)
{
    wchar_t here[32768]{};
    GetCurrentDirectoryW(ARRAYSIZE(here), here);
    std::wstring project = here;
    for (int i = 1; i + 1 < count; i += 2)
        if (!wcscmp(arguments[i], L"--project")) project = arguments[i + 1];
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    Todo::Server server(project);
    for (std::string line; std::getline(std::cin, line);)
    {
        if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        if (auto answer = server.Answer(line)) std::cout << *answer << '\n' << std::flush;
    }
    return 0;
}
