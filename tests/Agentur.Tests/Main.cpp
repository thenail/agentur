#include "Test.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include "Json.h"

// With an argument, only the tests whose names hold it; with one that begins
// with a -, only those whose names do not. So a slow run can be done in parts.
int main(int count, char** arguments)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int failed = 0, run = 0;

    for (auto const& test : Test::Registry())
    {
        if (count > 1 && (arguments[1][0] == '-' ? std::strstr(test.Name, arguments[1] + 1) != nullptr : !std::strstr(test.Name, arguments[1]))) continue;
        ++run;
        auto began = std::chrono::steady_clock::now();
        try
        {
            test.Body();
        }
        catch (Test::Failure const& failure)
        {
            ++failed;
            std::printf("FAIL  %s\n      %s\n", test.Name, failure.Message.c_str());
        }
        catch (std::exception const& ex)
        {
            ++failed;
            std::printf("FAIL  %s\n      threw: %s\n", test.Name, ex.what());
        }
        catch (...)
        {
            // Core's own error types may be plain structs that
            // are not std::exceptions; one escaping is still a failure.
            ++failed;
            std::printf("FAIL  %s\n      threw something other than a std::exception\n", test.Name);
        }
        auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        if (took > 2) std::printf("slow  %s (%.0f s)\n", test.Name, took);
    }

    std::printf("\n%d tests, %d failed\n", run, failed);
    return failed;
}
