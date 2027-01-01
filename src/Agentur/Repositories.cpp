#include "pch.h"
#include "Repositories.h"
#include <algorithm>
#include <cwctype>
#include "Agents/Message.h"
#include "Git/View.h"
#include "Native/Git.h"
#include "Strings.h"
#include "Trace.h"

namespace Agentur
{
    using Core::Git::Change;
    using Core::Git::File;
    using Core::Json::Value;
    namespace Git = Native::Git;

    namespace
    {
        /// What stands for a repository without any commit.
        constexpr wchar_t Nothing[] = L"4b825dc642cb6eb9a060e54bf8d69288fbee4904";
        /// No more of a file than this is shown, or has its lines counted.
        constexpr size_t MostText = 2 * 1024 * 1024;
        constexpr long long MostCounted = 32 * 1024 * 1024;
        /// A picture larger than this opens in the editor.
        constexpr size_t MostPicture = 16 * 1024 * 1024;
        /// And a PDF larger than this.
        constexpr size_t MostPdf = 32 * 1024 * 1024;
        constexpr ULONGLONG LongAgo = 5 * 60 * 1000;
        /// New ones that the chat is told of at once.
        constexpr int MostNew = 5;

        Core::Chat::Say Say()
        {
            return [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Strings::Format(key, values); };
        }

        std::wstring OnDisk(std::wstring const& top, std::wstring const& path)
        {
            auto whole = top + L"\\" + path;
            std::replace(whole.begin(), whole.end(), L'/', L'\\');
            return whole;
        }

        std::optional<std::string> TextIn(std::wstring const& path, size_t most, long long* size = nullptr)
        {
            // Not through a link: it could lead out of the project.
            winrt::file_handle file{ CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr) };
            LARGE_INTEGER length{};
            if (!file || GetFileType(file.get()) != FILE_TYPE_DISK || !GetFileSizeEx(file.get(), &length)) return std::nullopt;
            if (size) *size = length.QuadPart;
            std::string text(static_cast<size_t>((std::min)(length.QuadPart, static_cast<LONGLONG>(most))), '\0');
            DWORD read = 0;
            if (!text.empty() && !ReadFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &read, nullptr)) return std::nullopt;
            text.resize(read);
            return text;
        }

        /// As git tells: a null among the first bytes.
        bool IsBinary(std::string_view text) { return text.substr(0, 8000).find('\0') != std::string_view::npos; }

        /// Whether a file is a picture or a PDF, by how it begins.
        bool IsSeen(std::wstring const& path)
        {
            auto head = TextIn(path, 1024);
            return head && (!Core::Agents::PictureKind(*head).empty() || head->find("%PDF-") != std::string::npos);
        }

        /// A file as it is now, for the viewer.
        Value Contents(std::wstring const& path)
        {
            auto blocks = Value::MakeArray();
            auto label = [&](std::wstring text)
            {
                auto block = Value::MakeObject();
                block.Set(L"t", L"label");
                block.Set(L"text", std::move(text));
                blocks.Append(block);
            };
            auto picture = [&](std::wstring const& kind, std::string_view bytes)
            {
                auto block = Value::MakeObject();
                block.Set(L"t", L"image");
                block.Set(L"src", L"data:" + kind + L";base64," + Core::Agents::Base64(bytes));
                blocks.Append(block);
            };
            // What cannot be shown says so, with the editor a click away.
            auto notShown = [&](long long size)
            {
                label(Strings::Get(L"FileNotShown"));
                if (size >= 0) label(Core::Chat::Bytes(size));
                return blocks;
            };
            long long size = -1;
            auto bytes = TextIn(path, MostPicture, &size);
            if (!bytes) return notShown(-1);
            if (auto kind = Core::Agents::PictureKind(*bytes); !kind.empty())
            {
                if (size > static_cast<long long>(MostPicture)) return notShown(size);
                picture(kind, *bytes);
                return blocks;
            }
            // A PDF in the browser's own viewer, which reads it in its sandbox.
            if (bytes->substr(0, 1024).find("%PDF-") != std::string::npos)
            {
                if (size > static_cast<long long>(MostPdf)) return notShown(size);
                if (size > static_cast<long long>(bytes->size())) bytes = TextIn(path, MostPdf, &size);
                if (!bytes || size > static_cast<long long>(bytes->size())) return notShown(size);
                auto block = Value::MakeObject();
                block.Set(L"t", L"pdf");
                block.Set(L"data", Core::Agents::Base64(*bytes));
                blocks.Append(block);
                return blocks;
            }
            if (IsBinary(*bytes)) return notShown(size);
            // Of a long one, its beginning.
            bool cut = size > static_cast<long long>(MostText);
            if (cut)
            {
                bytes->resize(MostText);
                // Not halfway through a letter.
                while (!bytes->empty() && (static_cast<unsigned char>(bytes->back()) & 0xC0) == 0x80) bytes->pop_back();
                if (!bytes->empty() && static_cast<unsigned char>(bytes->back()) >= 0xC0) bytes->pop_back();
            }
            // A drawing is shown too, above what it is made of; as a picture
            // it runs nothing.
            if (!cut && path.size() > 4 && _wcsicmp(path.c_str() + path.size() - 4, L".svg") == 0) picture(L"image/svg+xml", *bytes);
            for (auto const& block : Core::Git::FileBlocks(Core::Json::FromUtf8(*bytes), path, Say()).Items()) blocks.Append(block);
            if (cut && blocks.Items().size() == 1) label(Strings::Get(L"GitCut"));
            return blocks;
        }

        void CountNew(std::wstring const& top, std::vector<File>& files)
        {
            long long left = MostCounted;
            for (auto& file : files)
            {
                if (!file.Untracked || file.Path.ends_with(L"/") || left <= 0) continue;
                long long size = 0;
                auto text = TextIn(OnDisk(top, file.Path), MostText, &size);
                if (!text) continue;
                left -= static_cast<long long>(text->size());
                file.Binary = IsBinary(*text);
                file.Counted = file.Binary || size <= static_cast<long long>(MostText);
                if (file.Binary) continue;
                file.Added = static_cast<int>(std::count(text->begin(), text->end(), '\n')) + (!text->empty() && text->back() != '\n');
            }
        }

        std::vector<std::wstring> With(std::vector<std::wstring> all, File const& file)
        {
            all.insert(all.end(), { L"--no-ext-diff", L"--no-textconv", L"--ignore-submodules=dirty", L"-M", L"--" });
            // From the top, whatever signs its name has.
            if (!file.From.empty()) all.push_back(L":(top,literal)" + file.From);
            all.push_back(L":(top,literal)" + file.Path);
            return all;
        }

        long long SizeAt(std::wstring const& folder, std::wstring const& what)
        {
            auto told = Git::Run(folder, { L"cat-file", L"-s", what });
            return told.Ok ? _atoi64(told.Text.c_str()) : -1;
        }

        Value Drawn(std::wstring const& folder, Git::Output const& told, File const& file, std::function<std::pair<long long, long long>()> const& sizes, bool whole)
        {
            if (file.Binary || told.Text.find("\nBinary files ") != std::string::npos)
            {
                auto [before, after] = sizes();
                return Core::Git::SizeBlocks(before, after, Say());
            }
            if (!told.Ok) Trace::Log(L"git: no diff in " + folder);
            return Core::Git::DiffBlocks(Core::Json::FromUtf8(told.Text), file.Path, Say(), whole);
        }

        /// What git writes of a file. whole: with every line of it, if it is
        /// not too long; otherwise those around the changes, as always.
        Git::Output Changes(std::wstring const& folder, std::vector<std::wstring> const& command, File const& file, bool whole)
        {
            if (whole)
            {
                auto all = command;
                all.push_back(L"--unified=1000000");
                auto told = Git::Run(folder, With(std::move(all), file), 60'000, MostText);
                if (told.Ok && !told.Cut && std::count(told.Text.begin(), told.Text.end(), '\n') <= static_cast<long long>(Core::Git::MostWhole)) return told;
            }
            return Git::Run(folder, With(command, file), 60'000, MostText);
        }

        std::vector<Core::Git::Commit> Log(std::wstring const& folder, std::wstring const& what, int most)
        {
            auto told = Git::Run(folder, { L"log", what, L"-n", std::to_wstring(most), Core::Git::LogFormat, L"--shortstat", L"--no-ext-diff", L"--no-textconv", L"--ignore-submodules=dirty", L"--" });
            return told.Ok ? Core::Git::ParseLog(told.Text) : std::vector<Core::Git::Commit>();
        }
    }

    Repositories::Repositories(winrt::Microsoft::UI::Dispatching::DispatcherQueue const& dispatcher)
        : m_dispatcher(dispatcher), m_reader(std::make_unique<Worker>()), m_asked(std::make_unique<Worker>())
    {
        m_rounds = dispatcher.CreateTimer();
        m_rounds.Interval(std::chrono::milliseconds(500));
        m_rounds.Tick([this](auto&&, auto&&) { Rounds(); });
    }

    Repositories::~Repositories()
    {
        m_alive.reset();
        m_rounds.Stop();
        Git::Stop();
        m_reader.reset();
        m_asked.reset();
    }

    std::wstring Repositories::KeyOf(std::wstring folder)
    {
        std::transform(folder.begin(), folder.end(), folder.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
        while (folder.size() > 3 && folder.back() == L'\\') folder.pop_back();
        return folder;
    }

    Repositories::Repository const* Repositories::Of(std::wstring const& folder) const
    {
        auto there = m_all.find(KeyOf(folder));
        return there != m_all.end() && there->second.Known ? &there->second : nullptr;
    }

    void Repositories::SetDetailed(std::wstring const& folder)
    {
        m_detailed = folder.empty() ? folder : KeyOf(folder);
        if (auto there = m_all.find(m_detailed); there != m_all.end() && !there->second.Counted) Look(folder, Why::Asked);
    }

    void Repositories::Look(std::wstring const& folder, Why why)
    {
        if (folder.empty()) return;
        auto& entry = m_all[KeyOf(folder)];
        entry.Folder = folder;
        bool old = !entry.ReadAt || GetTickCount64() - entry.ReadAt > LongAgo;
        if (why == Why::Shown && !old) return;
        // One that is not in git now can come to be; that is seen later.
        if (why == Why::Step && entry.Known && (entry.Slow() || !entry.Git)) return;
        entry.Wanted = true;
        entry.AtOnce = entry.AtOnce || why == Why::Asked;
        Rounds();
    }

    void Repositories::Rounds()
    {
        bool more = false;
        auto now = GetTickCount64();
        for (auto& [key, entry] : m_all)
        {
            if (!entry.Wanted) continue;
            // Twice a minute would be often enough for one that takes ten
            // seconds; every other second for one that takes none.
            auto between = (std::max)(2'000ULL, 5 * (std::min)(entry.Took, 12'000ULL));
            if (!entry.Reading && (entry.AtOnce || !entry.ReadAt || now - entry.ReadAt >= between)) Read(entry);
            else more = true;
        }
        if (more && !m_rounds.IsRunning()) m_rounds.Start();
        else if (!more && m_rounds.IsRunning()) m_rounds.Stop();
    }

    void Repositories::Post(std::function<void()> work)
    {
        m_dispatcher.TryEnqueue([alive = std::weak_ptr(m_alive), work = std::move(work)] { if (alive.lock()) work(); });
    }

    void Repositories::Read(Entry& entry)
    {
        entry.Wanted = entry.AtOnce = false;
        entry.Reading = true;
        auto key = KeyOf(entry.Folder);
        m_reader->Post([this, key, folder = entry.Folder, before = static_cast<Repository const&>(entry), detailed = key == m_detailed]
        {
            auto began = GetTickCount64();
            Repository now = before;
            now.Known = true;
            now.Counted = false;
            // An empty folder can become a repository, so that is asked anew.
            if (!now.Git)
            {
                auto where = Git::Run(folder, { L"rev-parse", L"--show-toplevel", L"--show-prefix" });
                auto told = Core::Json::FromUtf8(where.Text);
                auto end = told.find(L'\n');
                now.Git = where.Ok && end != std::wstring::npos;
                if (now.Git)
                {
                    now.Top = told.substr(0, end);
                    now.Within = told.substr(end + 1, told.find(L'\n', end + 1) - end - 1);
                }
            }
            std::vector<Core::Git::Commit> fresh;
            if (now.Git)
            {
                auto told = Git::Run(folder, { L"status", L"--porcelain=v2", L"--branch", L"--untracked-files=all", L"--ignore-submodules=dirty", L"-z", L"--", L"." });
                now.Git = told.Ok;
                now.Now = Core::Git::ParseStatus(told.Text, MostFiles);
                auto const& was = before.Now;
                if (told.Ok && before.Git && !was.Commit.empty() && !now.Now.Commit.empty() && was.Commit != now.Now.Commit && was.Branch == now.Now.Branch &&
                    Git::Run(folder, { L"merge-base", L"--is-ancestor", was.Commit, now.Now.Commit }).Ok)
                {
                    fresh = Log(folder, was.Commit + L".." + now.Now.Commit, MostNew);
                    std::reverse(fresh.begin(), fresh.end());
                }
            }
            auto tell = [&](bool last)
            {
                auto took = GetTickCount64() - began;
                Post([this, key, now, last, took, fresh = std::exchange(fresh, {})]
                {
                    auto& entry = m_all[key];
                    bool different = !entry.Known || entry.Git != now.Git || entry.Now != now.Now || entry.Counted != now.Counted;
                    static_cast<Repository&>(entry) = now;
                    entry.Reading = !last;
                    if (last)
                    {
                        entry.ReadAt = GetTickCount64();
                        entry.Took = took;
                        if (took > 1'000) Trace::Log(L"git: reading a project took " + std::to_wstring(took) + L" ms");
                    }
                    auto folder = entry.Folder;
                    if (!fresh.empty()) Committed(folder, fresh);
                    // Also when it is the same: the lines of a file can have
                    // changed though there are as many.
                    if (different || (last && key == m_detailed)) Changed(folder);
                    if (last) Rounds();
                });
            };
            if (!detailed || !now.Git || now.Now.Files.empty())
            {
                now.Counted = now.Git && now.Now.Files.empty();
                return tell(true);
            }
            // How many there are at once; their lines when they are counted,
            // and until then as they were.
            Core::Git::Count(now.Now.Files, before.Now.Files);
            tell(false);
            auto lines = Git::Run(folder, { L"diff", now.Now.Commit.empty() ? Nothing : L"HEAD", L"--numstat", L"-z", L"--no-ext-diff", L"--no-textconv", L"--ignore-submodules=dirty", L"--", L"." });
            for (auto& file : now.Now.Files)
            {
                file.Counted = file.Binary = false;
                file.Added = file.Removed = 0;
            }
            Core::Git::Count(now.Now.Files, Core::Git::ParseChanges(lines.Text));
            CountNew(now.Top, now.Now.Files);
            now.Counted = true;
            tell(true);
        });
    }

    // ------------------------------------------------------- for the page

    template <class Result>
    void Repositories::Ask(std::function<Result()> work, std::function<void(Result const&)> then)
    {
        m_asked->Post([this, work = std::move(work), then = std::move(then)]
        {
            auto result = std::make_shared<Result>(work());
            Post([result, then] { then(*result); });
        });
    }

    void Repositories::DiffSince(std::wstring const& folder, std::wstring const& base, File const& file, Blocks then, bool whole)
    {
        auto repository = Of(folder);
        if (!repository) return;
        auto from = !base.empty() ? base : repository->Now.Commit.empty() ? std::wstring(Nothing) : std::wstring(L"HEAD");
        Ask<Value>([folder, file, from, whole, top = repository->Top]
        {
            auto path = OnDisk(top, file.Path);
            // Opened, a picture or a PDF is seen as it is now.
            if (whole && file.Is != Change::Deleted && IsSeen(path)) return Contents(path);
            if (file.Untracked)
            {
                long long size = 0;
                auto text = TextIn(path, MostText, &size);
                if (!text) return Core::Git::DiffBlocks(L"", file.Path, Say());
                if (IsBinary(*text)) return Core::Git::SizeBlocks(-1, size, Say());
                return Core::Git::NewFileBlocks(Core::Json::FromUtf8(*text), file.Path, Say(), whole);
            }
            auto told = Changes(folder, { L"diff", from }, file, whole);
            return Drawn(folder, told, file, [&]
            {
                WIN32_FILE_ATTRIBUTE_DATA now{};
                auto size = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &now) ? static_cast<long long>(now.nFileSizeHigh) << 32 | now.nFileSizeLow : -1;
                return std::pair{ SizeAt(folder, from + L":" + (file.From.empty() ? file.Path : file.From)), size };
            }, whole);
        }, std::move(then));
    }

    void Repositories::DiffIn(std::wstring const& folder, std::wstring const& commit, File const& file, Blocks then, bool whole)
    {
        Ask<Value>([folder, commit, file, whole]
        {
            // A merge as what it brought to the branch.
            auto told = Changes(folder, { L"show", L"--format=", L"-m", L"--first-parent", commit }, file, whole);
            return Drawn(folder, told, file, [&]
            {
                return std::pair{ SizeAt(folder, commit + L"~:" + (file.From.empty() ? file.Path : file.From)), SizeAt(folder, commit + L":" + file.Path) };
            }, whole);
        }, std::move(then));
    }

    void Repositories::Whole(std::wstring const& folder, std::wstring const& path, Blocks then)
    {
        // As the Git view shows it, when git has it among what has changed.
        if (auto repository = Of(folder); repository && repository->Git && !repository->Top.empty())
        {
            auto top = repository->Top;
            std::replace(top.begin(), top.end(), L'/', L'\\');
            if (!top.ends_with(L'\\')) top += L'\\';
            if (path.size() > top.size() && _wcsnicmp(path.c_str(), top.c_str(), top.size()) == 0)
            {
                auto within = path.substr(top.size());
                std::replace(within.begin(), within.end(), L'\\', L'/');
                for (auto const& each : repository->Now.Files)
                {
                    bool folderOf = each.Untracked && each.Path.ends_with(L'/') && _wcsnicmp(within.c_str(), each.Path.c_str(), each.Path.size()) == 0;
                    if (!folderOf && _wcsicmp(within.c_str(), each.Path.c_str()) != 0) continue;
                    auto file = each;
                    if (folderOf) file = File{ within, {}, Change::New, false, true };
                    // A picture is shown as one below.
                    if (file.Binary || file.Is == Change::Deleted) break;
                    file.Path = within;
                    DiffSince(folder, {}, file, std::move(then), true);
                    return;
                }
            }
        }
        Ask<Value>([path] { return Contents(path); }, std::move(then));
    }

    void Repositories::Since(std::wstring const& folder, std::wstring const& base, Files then)
    {
        auto repository = Of(folder);
        if (!repository) return;
        Ask<std::vector<File>>([folder, base, top = repository->Top, now = repository->Now.Files]
        {
            auto told = Git::Run(folder, { L"diff", base, L"--raw", L"--numstat", L"-z", L"--no-ext-diff", L"--no-textconv", L"--ignore-submodules=dirty", L"--", L"." });
            auto files = Core::Git::ParseChanges(told.Text);
            std::vector<File> fresh;
            for (auto const& each : now)
                if (each.Untracked) fresh.push_back(each);
            CountNew(top, fresh);
            files.insert(files.end(), fresh.begin(), fresh.end());
            std::sort(files.begin(), files.end(), [](auto const& a, auto const& b) { return a.Path < b.Path; });
            return files;
        }, std::move(then));
    }

    void Repositories::FilesIn(std::wstring const& folder, std::wstring const& commit, Files then)
    {
        Ask<std::vector<File>>([folder, commit]
        {
            auto told = Git::Run(folder, { L"show", L"--format=", L"-m", L"--first-parent", L"--raw", L"--numstat", L"-z", L"--no-ext-diff", L"--no-textconv", L"--ignore-submodules=dirty", commit, L"--" });
            return Core::Git::ParseChanges(told.Text);
        }, std::move(then));
    }

    void Repositories::Branches(std::wstring const& folder, std::function<void(std::vector<Core::Git::Branch> const&)> then)
    {
        Ask<std::vector<Core::Git::Branch>>([folder]
        {
            auto read = [&](wchar_t const* format)
            {
                return Git::Run(folder, { L"for-each-ref", L"--sort=-committerdate", L"--count=" + std::to_wstring(MostBranches), format, L"refs/heads/", L"refs/remotes/" });
            };
            auto told = read(Core::Git::BranchFormat);
            // Before git 2.41, or before the first commit, it cannot count.
            if (!told.Ok) told = read(Core::Git::OldBranchFormat);
            if (!told.Ok) Trace::Log(L"git: no branches in " + folder);
            return told.Ok ? Core::Git::ParseBranches(told.Text) : std::vector<Core::Git::Branch>();
        }, std::move(then));
    }

    void Repositories::Commits(std::wstring const& folder, std::function<void(std::vector<Core::Git::Commit> const&)> then, std::wstring const& branch)
    {
        auto repository = Of(folder);
        if (!repository) return;
        Ask<std::vector<Core::Git::Commit>>([folder, now = repository->Now, branch]
        {
            if (now.Commit.empty()) return std::vector<Core::Git::Commit>();
            // Of another, what it would bring if it were merged here.
            if (!branch.empty()) return Log(folder, L"HEAD..refs/heads/" + branch, MostCommits);
            auto commits = Log(folder, L"HEAD", MostCommits);
            // Without a branch on a server there is nowhere to push to.
            if (now.Ahead > 0)
            {
                auto told = Git::Run(folder, { L"rev-list", L"-n", L"1000", L"@{upstream}..HEAD" });
                auto ids = Core::Json::FromUtf8(told.Text);
                for (auto& commit : commits) commit.Unpushed = ids.find(commit.Id) != std::wstring::npos;
            }
            return commits;
        }, std::move(then));
    }
}
