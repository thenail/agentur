#include "Test.h"
#include "Instructions.h"
#include "Store/Store.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace Agentur::Core;
namespace fs = std::filesystem;

namespace
{
    struct Place
    {
        fs::path Folder = fs::temp_directory_path() / (L"agentur-instructions-" + std::to_wstring(GetCurrentProcessId()));
        Place() { fs::remove_all(Folder); fs::create_directories(Folder); }
        ~Place() { std::error_code e; fs::remove_all(Folder, e); }
        void Put(fs::path const& name) const
        {
            fs::create_directories((Folder / name).parent_path());
            std::ofstream(Folder / name) << "Be kind.";
        }
    };

    Instructions::File const* Of(std::vector<Instructions::File> const& files, fs::path const& path)
    {
        for (auto const& each : files)
            if (each.Path == path.wstring()) return &each;
        return nullptr;
    }

    std::string Read(fs::path const& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), {});
    }
}

TEST(Instructions_FindsWhatEachAgentReads)
{
    Place place;
    auto project = place.Folder / L"project", home = place.Folder / L"home";
    place.Put(L"project\\CLAUDE.md");
    place.Put(L"project\\.github\\instructions\\tests.instructions.md");
    place.Put(L"project\\.github\\instructions\\notes.md");
    place.Put(L"project\\.claude\\rules\\style.md");
    place.Put(L"home\\.claude\\CLAUDE.md");
    place.Put(L"home\\.copilot\\copilot-instructions.md");

    auto files = Instructions::In(project.wstring(), home.wstring(), (home / L".claude").wstring());
    CHECK_EQ(size_t(5), files.size());
    // Without an AGENTS.md, OpenCode reads CLAUDE.md.
    auto claude = Of(files, project / L"CLAUDE.md");
    CHECK(claude && claude->Agents == (std::vector<std::wstring>{ L"claude", L"copilot", L"opencode" }) && !claude->Everywhere);
    CHECK(Of(files, project / L".github\\instructions\\tests.instructions.md"));
    // Only those that end so.
    CHECK(!Of(files, project / L".github\\instructions\\notes.md"));
    CHECK(Of(files, project / L".claude\\rules\\style.md")->Agents == std::vector<std::wstring>{ L"claude" });
    auto own = Of(files, home / L".claude\\CLAUDE.md");
    CHECK(own && own->Everywhere && own->Agents == (std::vector<std::wstring>{ L"claude", L"opencode" }));

    place.Put(L"project\\AGENTS.md");
    place.Put(L"home\\.config\\opencode\\AGENTS.md");
    files = Instructions::In(project.wstring(), home.wstring(), (home / L".claude").wstring());
    CHECK(Of(files, project / L"CLAUDE.md")->Agents == (std::vector<std::wstring>{ L"claude", L"copilot" }));
    CHECK(Of(files, project / L"AGENTS.md")->Agents == (std::vector<std::wstring>{ L"copilot", L"opencode" }));
    CHECK(Of(files, home / L".claude\\CLAUDE.md")->Agents == std::vector<std::wstring>{ L"claude" });
    CHECK(Instructions::In((place.Folder / L"none").wstring(), L"", L"").empty());
}

TEST(Instructions_TheUsersOwnAreToldAndWritten)
{
    CHECK(Instructions::About(L"  \r\n ").empty());
    auto about = Instructions::About(L"\n Answer in Swedish.\n\n");
    CHECK(about.find(L"Agentur") != std::wstring::npos);
    CHECK(about.ends_with(L"\n\nAnswer in Swedish.\n"));

    Place place;
    auto file = place.Folder / L".github\\instructions\\project.instructions.md";
    CHECK(Instructions::WriteRules(place.Folder.wstring(), about));
    auto text = Read(file);
    CHECK(text.starts_with("---\napplyTo: \"**\"\n---\n") && text.ends_with("Answer in Swedish.\n"));
    // None: taken away, which is no failure when it is not there.
    CHECK(Instructions::WriteRules(place.Folder.wstring(), L""));
    CHECK(!fs::exists(file));
    CHECK(Instructions::WriteRules(place.Folder.wstring(), L""));
}

TEST(Instructions_FoldersAreKeptAsLines)
{
    std::vector<std::wstring> folders{ L"C:\\Specs", L"D:\\Shared library" };
    CHECK_EQ(std::wstring(L"C:\\Specs\nD:\\Shared library"), Instructions::Join(folders));
    CHECK(Instructions::Split(Instructions::Join(folders)) == folders);
    CHECK(Instructions::Split(L"").empty() && Instructions::Join({}).empty());
    CHECK(Instructions::Split(L"\nC:\\A\n\n") == std::vector<std::wstring>{ L"C:\\A" });

    fs::path db = fs::temp_directory_path() / (L"agentur-instructions-db-" + std::to_wstring(GetCurrentProcessId()) + L".db");
    {
        Agentur::Core::Store::Store store(db.wstring());
        auto project = store.ProjectFor(L"C:\\Dev\\Demo");
        CHECK(project.Folders.empty() && project.Instructions.empty());
        project.Folders = folders;
        project.Instructions = L"Answer in Swedish.";
        store.Put(project);
    }
    {
        Agentur::Core::Store::Store store(db.wstring());
        auto again = store.ProjectFor(L"C:\\Dev\\Demo");
        CHECK(again.Folders == folders);
        CHECK_EQ(std::wstring(L"Answer in Swedish."), again.Instructions);
    }
    std::error_code e;
    fs::remove(db, e);
}
