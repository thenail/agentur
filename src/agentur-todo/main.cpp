#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <iostream>
#include <string>
#include "Others/Others.h"
#include "Todo/TodoServer.h"

// The to-do list for an agent (DESIGN.md section 8, "The to-do list"), or with --others
// what it is told of the conversations beside it (section 5, "Several in one
// folder"). Agentur has each agent start one of each, and they end when the
// agent closes their input.
//
//   agentur-todo [--project <folder>]
//   agentur-todo --others --data <Agentur's folder> --conversation <id> --folder <folder>

using namespace Agentur::Core;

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
