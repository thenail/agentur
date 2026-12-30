#include "pch.h"
#include "Git/Git.h"
#include "Json.h"
#include <algorithm>
#include <charconv>
#include <cwctype>
#include <map>
#include <optional>

namespace Agentur::Core::Git
{
    namespace
    {
        int Number(std::string_view text)
        {
            int number = 0;
            std::from_chars(text.data(), text.data() + text.size(), number);
            return number;
        }

        /// Up to the sign, which is taken out as well.
        std::string_view Next(std::string_view& rest, char until)
        {
            auto end = rest.find(until);
            auto part = rest.substr(0, end);
            rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
            return part;
        }

        std::string_view After(std::string_view text, int spaces)
        {
            while (spaces--) Next(text, ' ');
            return text;
        }

        Change ChangeOf(char staged, char there)
        {
            if (staged == 'D' || there == 'D') return Change::Deleted;
            if (staged == 'A' || there == 'A' || staged == 'C' || there == 'C') return Change::New;
            if (staged == 'R' || there == 'R') return Change::Renamed;
            return Change::Modified;
        }
    }

    Status ParseStatus(std::string_view output, size_t most)
    {
        Status status;
        while (!output.empty())
        {
            auto entry = Next(output, '\0');
            if (entry.size() < 2) continue;
            if (entry[0] == '#')
            {
                auto value = After(entry, 2);
                if (entry.starts_with("# branch.oid ")) status.Commit = value == "(initial)" ? L"" : Json::FromUtf8(value);
                else if (entry.starts_with("# branch.head ")) status.Branch = value == "(detached)" ? L"" : Json::FromUtf8(value);
                else if (entry.starts_with("# branch.upstream ")) status.Upstream = Json::FromUtf8(value);
                else if (entry.starts_with("# branch.ab +"))
                {
                    status.Ahead = Number(value.substr(1));
                    if (auto minus = value.find('-'); minus != std::string_view::npos) status.Behind = Number(value.substr(minus + 1));
                }
                continue;
            }
            File file;
            std::string_view path;
            if (entry[0] == '?')
            {
                path = entry.substr(2);
                file.Is = Change::New;
                file.Untracked = true;
            }
            else if (entry.size() > 4 && (entry[0] == '1' || entry[0] == '2'))
            {
                file.Is = ChangeOf(entry[2], entry[3]);
                file.Staged = entry[2] != '.' && entry[3] == '.';
                path = After(entry, entry[0] == '1' ? 8 : 9);
                if (entry[0] == '2') file.From = Json::FromUtf8(Next(output, '\0'));
            }
            else if (entry[0] == 'u')
            {
                file.Is = Change::Conflict;
                path = After(entry, 10);
            }
            else continue;
            ++status.Total;
            if (status.Files.size() >= most) continue;
            file.Path = Json::FromUtf8(path);
            status.Files.push_back(std::move(file));
        }
        return status;
    }

    std::vector<File> ParseChanges(std::string_view output)
    {
        std::vector<File> files;
        std::map<std::wstring, size_t> at;
        auto of = [&](std::string_view path) -> File&
        {
            auto name = Json::FromUtf8(path);
            auto [there, fresh] = at.emplace(name, files.size());
            if (fresh)
            {
                files.emplace_back();
                files.back().Path = std::move(name);
            }
            return files[there->second];
        };
        while (!output.empty())
        {
            // `git show` puts a line end between the commit and its files.
            while (!output.empty() && output[0] == '\n') output.remove_prefix(1);
            auto entry = Next(output, '\0');
            if (entry.empty()) continue;
            if (entry[0] == ':')
            {
                // ":100644 100644 before after M", and then the names.
                auto kind = entry.substr(entry.find_last_of(' ') + 1);
                auto letter = kind.empty() ? 'M' : kind[0];
                auto name = Next(output, '\0');
                std::string_view from;
                if (letter == 'R' || letter == 'C')
                {
                    from = name;
                    name = Next(output, '\0');
                }
                auto& file = of(name);
                file.Is = letter == 'U' ? Change::Conflict : ChangeOf(letter, '.');
                if (letter == 'R') file.From = Json::FromUtf8(from);
                continue;
            }
            auto added = Next(entry, '\t');
            auto removed = Next(entry, '\t');
            auto name = entry;
            std::string_view from;
            if (name.empty())
            {
                from = Next(output, '\0');
                name = Next(output, '\0');
            }
            if (name.empty()) continue;
            auto& file = of(name);
            if (!from.empty() && file.From.empty() && file.Is == Change::Modified)
            {
                file.From = Json::FromUtf8(from);
                file.Is = Change::Renamed;
            }
            file.Counted = true;
            file.Binary = added == "-";
            file.Added = Number(added);
            file.Removed = Number(removed);
        }
        return files;
    }

    void Count(std::vector<File>& files, std::vector<File> const& counted)
    {
        std::map<std::wstring_view, File const*> by;
        for (auto const& each : counted) by[each.Path] = &each;
        for (auto& file : files)
        {
            auto there = by.find(file.Path);
            if (there == by.end()) continue;
            file.Counted = true;
            file.Binary = there->second->Binary;
            file.Added = there->second->Added;
            file.Removed = there->second->Removed;
        }
    }

    std::vector<Commit> ParseLog(std::string_view output)
    {
        std::vector<Commit> commits;
        Next(output, '\x1e');
        while (!output.empty())
        {
            auto entry = Next(output, '\x1e');
            Commit commit;
            commit.Id = Json::FromUtf8(Next(entry, '\x1f'));
            double seconds = 0;
            auto time = Next(entry, '\x1f');
            std::from_chars(time.data(), time.data() + time.size(), seconds);
            commit.Time = seconds * 1000;
            commit.Title = Json::FromUtf8(Next(entry, '\n'));
            // " 3 files changed, 5 insertions(+)", on a line of its own.
            if (auto digit = entry.find_first_of("0123456789"); digit != std::string_view::npos) commit.Files = Number(entry.substr(digit));
            if (!commit.Id.empty()) commits.push_back(std::move(commit));
        }
        return commits;
    }

    std::vector<Branch> ParseBranches(std::string_view output)
    {
        std::vector<Branch> branches;
        while (!output.empty())
        {
            auto line = Next(output, '\n');
            auto ref = Next(line, '\0');
            Branch branch;
            constexpr std::string_view heads = "refs/heads/", remotes = "refs/remotes/";
            if (ref.starts_with(heads)) ref.remove_prefix(heads.size());
            else if (ref.starts_with(remotes))
            {
                ref.remove_prefix(remotes.size());
                branch.Remote = true;
                // "origin" alone, or what stands for its default branch.
                if (ref.find('/') == std::string_view::npos || ref.ends_with("/HEAD")) continue;
            }
            else continue;
            if (ref.empty()) continue;
            branch.Name = Json::FromUtf8(ref);
            branch.Commit = Json::FromUtf8(Next(line, '\0'));
            double seconds = 0;
            auto time = Next(line, '\0');
            std::from_chars(time.data(), time.data() + time.size(), seconds);
            branch.Time = seconds * 1000;
            branch.Worktree = Json::FromUtf8(Next(line, '\0'));
            if (auto counts = Next(line, '\0'); !counts.empty())
            {
                auto space = counts.find(' ');
                if (space != std::string_view::npos)
                {
                    branch.Ahead = Number(counts.substr(0, space));
                    branch.Behind = Number(counts.substr(space + 1));
                }
            }
            branches.push_back(std::move(branch));
        }
        return branches;
    }

    std::wstring LocalName(Branch const& branch)
    {
        return branch.Remote ? branch.Name.substr(branch.Name.find(L'/') + 1) : branch.Name;
    }

    std::vector<Branch> Startable(std::vector<Branch> const& branches)
    {
        std::vector<Branch> startable;
        auto here = [&](std::wstring const& name)
        {
            return std::any_of(branches.begin(), branches.end(), [&](auto const& each) { return !each.Remote && each.Name == name; }) ||
                   std::any_of(startable.begin(), startable.end(), [&](auto const& each) { return LocalName(each) == name; });
        };
        for (auto const& each : branches)
            if (!each.Remote && each.Worktree.empty()) startable.push_back(each);
        // One on two servers is offered once, from the first.
        for (auto const& each : branches)
            if (each.Remote && !here(LocalName(each))) startable.push_back(each);
        return startable;
    }

    std::wstring NameFrom(std::wstring_view text)
    {
        // Letters that are an a to z with something on it.
        static std::map<wchar_t, wchar_t> const plain{ { L'\x00E5', L'a' }, { L'\x00E4', L'a' }, { L'\x00E1', L'a' }, { L'\x00E0', L'a' }, { L'\x00E2', L'a' }, { L'\x00E6', L'a' },
            { L'\x00F6', L'o' }, { L'\x00F8', L'o' }, { L'\x00F3', L'o' }, { L'\x00F4', L'o' }, { L'\x00E9', L'e' }, { L'\x00E8', L'e' }, { L'\x00EA', L'e' }, { L'\x00EB', L'e' },
            { L'\x00FC', L'u' }, { L'\x00FA', L'u' }, { L'\x00ED', L'i' }, { L'\x00EF', L'i' }, { L'\x00F1', L'n' }, { L'\x00E7', L'c' } };
        constexpr size_t Longest = 40;
        std::wstring name;
        for (auto c : text)
        {
            c = static_cast<wchar_t>(towlower(c));
            if (auto letter = plain.find(c); letter != plain.end()) c = letter->second;
            bool fits = (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9');
            if (fits) name += c;
            else if (!name.empty() && name.back() != L'-') name += L'-';
        }
        if (name.size() > Longest)
        {
            // Whole words, when there are any.
            auto end = name.rfind(L'-', Longest);
            name.resize(end == std::wstring::npos ? Longest : end);
        }
        while (!name.empty() && name.back() == L'-') name.pop_back();
        // Windows has these for itself, whatever comes after.
        static std::wstring_view const taken[]{ L"con", L"prn", L"aux", L"nul" };
        if (std::find(std::begin(taken), std::end(taken), name) != std::end(taken)) name += L"-1";
        else if (name.size() == 4 && (name.starts_with(L"com") || name.starts_with(L"lpt")) && iswdigit(name[3])) name += L"-1";
        return name;
    }
}
