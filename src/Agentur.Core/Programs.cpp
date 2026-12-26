#include "pch.h"
#include "Programs.h"

namespace Agentur::Core::Process
{
    std::wstring Quote(std::wstring_view argument)
    {
        if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
            return std::wstring(argument);

        std::wstring quoted = L"\"";
        size_t slashes = 0;
        for (wchar_t c : argument)
        {
            if (c == L'\\')
            {
                ++slashes;
                continue;
            }
            // Backslashes count only before a quote, where each is doubled.
            quoted.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            quoted += c;
        }
        quoted.append(slashes * 2, L'\\');
        return quoted + L'"';
    }

    std::wstring CommandLine(std::wstring_view program, std::vector<std::wstring> const& arguments)
    {
        // The program's own name is read by simpler rules: quotes round it,
        // and no path has a quote in it.
        std::wstring line = L"\"" + std::wstring(program) + L"\"";
        for (auto const& argument : arguments) line += L" " + Quote(argument);
        return line;
    }

    std::optional<std::wstring> ParseVersion(std::wstring_view output)
    {
        auto digit = [](wchar_t c) { return c >= L'0' && c <= L'9'; };
        for (size_t i = 0; i < output.size(); ++i)
        {
            if (!digit(output[i]) || (i > 0 && (digit(output[i - 1]) || output[i - 1] == L'.'))) continue;
            size_t end = i;
            int dots = 0;
            while (end < output.size() &&
                   (digit(output[end]) || (output[end] == L'.' && end + 1 < output.size() && digit(output[end + 1]))))
            {
                if (output[end] == L'.') ++dots;
                ++end;
            }
            if (dots >= 2) return std::wstring(output.substr(i, end - i));
        }
        return std::nullopt;
    }

    int CompareVersions(std::wstring_view a, std::wstring_view b)
    {
        auto next = [](std::wstring_view& text)
        {
            long long number = 0;
            while (!text.empty() && text.front() != L'.')
            {
                if (text.front() >= L'0' && text.front() <= L'9' && number < 1'000'000'000)
                    number = number * 10 + (text.front() - L'0');
                text.remove_prefix(1);
            }
            if (!text.empty()) text.remove_prefix(1);
            return number;
        };
        while (!a.empty() || !b.empty())
        {
            auto x = next(a), y = next(b);
            if (x != y) return x < y ? -1 : 1;
        }
        return 0;
    }

    std::vector<std::wstring> SplitPath(std::wstring_view path)
    {
        std::vector<std::wstring> folders;
        std::set<std::wstring> seen;
        while (!path.empty())
        {
            auto end = path.find(L';');
            std::wstring folder(path.substr(0, end));
            path.remove_prefix(end == std::wstring_view::npos ? path.size() : end + 1);

            std::erase(folder, L'"');
            while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
            if (folder.empty()) continue;

            auto key = folder;
            for (auto& c : key) c = static_cast<wchar_t>(towlower(c));
            if (seen.insert(key).second) folders.push_back(std::move(folder));
        }
        return folders;
    }
}
