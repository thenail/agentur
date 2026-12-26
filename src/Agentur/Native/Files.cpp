#include "pch.h"
#include "Native/Files.h"
#include "Json.h"
#include "Native/Git.h"

namespace Agentur::Native::Files
{
    namespace
    {
        constexpr size_t Most = 50'000;

        std::vector<std::wstring> FromGit(std::wstring const& folder)
        {
            std::vector<std::wstring> files;
            auto told = Git::Run(folder, { L"ls-files", L"-z", L"--cached", L"--others", L"--exclude-standard", L"--deduplicate" }, 10'000);
            std::string_view rest = told.Text;
            while (told.Ok && !rest.empty() && files.size() < Most)
            {
                auto end = (std::min)(rest.find('\0'), rest.size());
                if (end) files.push_back(Core::Json::FromUtf8(rest.substr(0, end)));
                rest.remove_prefix((std::min)(end + 1, rest.size()));
            }
            return files;
        }

        std::vector<std::wstring> FromDisk(std::wstring const& root)
        {
            static std::set<std::wstring> const made{ L"node_modules", L"bin", L"obj", L"__pycache__", L"venv", L"packages" };
            std::vector<std::wstring> files;
            std::deque<std::wstring> folders{ L"" };
            while (!folders.empty() && files.size() < Most)
            {
                auto inside = std::move(folders.front());
                folders.pop_front();
                auto pattern = root + L"\\" + inside + L"*";
                std::replace(pattern.begin(), pattern.end(), L'/', L'\\');
                WIN32_FIND_DATAW found{};
                HANDLE search = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
                if (search == INVALID_HANDLE_VALUE) continue;
                do
                {
                    std::wstring name = found.cFileName;
                    if (name[0] == L'.' || (found.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
                    if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.push_back(inside + name);
                    else if (!(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !made.contains(name)) folders.push_back(inside + name + L"/");
                } while (files.size() < Most && FindNextFileW(search, &found));
                FindClose(search);
            }
            return files;
        }
    }

    std::vector<std::wstring> List(std::wstring const& folder)
    {
        auto files = FromGit(folder);
        return files.empty() ? FromDisk(folder) : files;
    }
}
