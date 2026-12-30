#include "pch.h"
#include "Settings.h"
#include "Central.h"

#include <ShlObj.h>
#include <appmodel.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace Agentur::Core
{
    namespace
    {
        std::wstring LocalAppData()
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)))
                result = path;
            CoTaskMemFree(path);
            return result;
        }

        std::optional<std::string> ReadAllBytes(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return std::nullopt;

            LARGE_INTEGER size{};
            std::optional<std::string> result;

            // A settings file larger than this is not a settings file.
            if (GetFileSizeEx(file, &size) && size.QuadPart < 16 * 1024 * 1024)
            {
                std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
                DWORD read = 0;
                if (::ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr))
                {
                    bytes.resize(read);
                    result = std::move(bytes);
                }
            }

            CloseHandle(file);
            return result;
        }

        int ReadInt(Json::Value const& object, wchar_t const* name, int fallback)
        {
            auto value = object.Find(name);
            return value && value->AsInt() ? *value->AsInt() : fallback;
        }

    }

    std::wstring PackageLocalState()
    {
        UINT32 length = 0;
        if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER) return {};
        std::wstring family(length, L'\0');
        if (GetCurrentPackageFamilyName(&length, family.data()) != ERROR_SUCCESS) return {};
        family.resize(length ? length - 1 : 0);

        PWSTR local = nullptr;
        std::wstring path;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
            path = std::wstring(local) + L"\\Packages\\" + family + L"\\LocalState";
        CoTaskMemFree(local);
        return path;
    }

    std::wstring DataOverride()
    {
        wchar_t folder[MAX_PATH]{};
        auto length = GetEnvironmentVariableW(L"AGENTUR_DATA", folder, MAX_PATH);
        return length > 0 && length < MAX_PATH ? std::wstring(folder, length) : std::wstring();
    }

    std::wstring AppSettings::DefaultDirectory()
    {
        if (auto data = DataOverride(); !data.empty()) return data;
        if (auto packaged = PackageLocalState(); !packaged.empty()) return packaged;
        return LocalAppData() + L"\\Agentur";
    }

    std::wstring AppSettings::DefaultPath()
    {
        return DefaultDirectory() + L"\\settings.json";
    }

    std::wstring AppSettings::AttachmentsDirectory() { return DefaultDirectory() + L"\\attachments"; }

    AppSettings AppSettings::LoadDefault()
    {
        return Load(DefaultPath());
    }

    AppSettings AppSettings::Load(std::wstring const& path)
    {
        auto bytes = ReadAllBytes(path);
        if (!bytes) return {};

        auto root = Json::Parse(Json::FromUtf8(*bytes));
        if (!root || root->GetKind() != Json::Value::Kind::Object) return {};

        return FromJson(*root);
    }

    bool AppSettings::Save(std::optional<std::wstring> const& path) const
    {
        auto target = path.value_or(DefaultPath());

        auto directory = target.substr(0, target.find_last_of(L'\\'));
        SHCreateDirectoryExW(nullptr, directory.c_str(), nullptr);

        auto temp = target + L".tmp";
        auto bytes = Json::ToUtf8(Json::Write(ToJson()));

        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;

        DWORD written = 0;
        bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
                  && written == bytes.size();
        CloseHandle(file);

        // Losing a preference is preferable to crashing the tray app.
        if (!ok)
        {
            DeleteFileW(temp.c_str());
            return false;
        }

        return MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    AppSettings AppSettings::FromJson(Json::Value const& root)
    {
        AppSettings s;
        s.MaxWorking = std::clamp(ReadInt(root, L"maxWorking", s.MaxWorking), MinWorking, MostWorking);
        s.IdleMinutes = std::clamp(ReadInt(root, L"idleMinutes", s.IdleMinutes), MinIdleMinutes, MostIdleMinutes);
        // It was once in pixels, and 14 of them the usual.
        auto size = ReadInt(root, L"textPercent", ReadInt(root, L"textSize", 14) * 100 / 14);
        s.TextSize = *std::min_element(std::begin(TextSizes), std::end(TextSizes), [&](int a, int b) { return std::abs(a - size) < std::abs(b - size); });
        s.Theme = Json::TextOf(root, L"theme");
        s.NavPaneWidth = std::clamp(ReadInt(root, L"navPaneWidth", s.NavPaneWidth), 200, 800);
        s.ChangesWidth = std::clamp(ReadInt(root, L"changesWidth", s.ChangesWidth), 0, 4000);
        s.BoardFree = std::clamp(ReadInt(root, L"boardFree", s.BoardFree), -1, 3);
        s.NavCollapsed = Json::IsSet(root, L"navCollapsed");
        s.LastShown = Json::TextOf(root, L"lastShown");
        s.LastAgent = Json::TextOf(root, L"lastAgent");
        s.ShowCommands = !root.Find(L"showCommands") || Json::IsSet(root, L"showCommands");
        s.NotifyNeedsYou = !root.Find(L"notifyNeedsYou") || Json::IsSet(root, L"notifyNeedsYou");
        s.NotifyDone = Json::IsSet(root, L"notifyDone");
        s.KeepAwake = Json::IsSet(root, L"keepAwake");
        s.UpdateAgents = !root.Find(L"updateAgents") || Json::IsSet(root, L"updateAgents");
        s.ShowHeat = Json::IsSet(root, L"showHeat");
        s.QuickShortcut = Json::TextOf(root, L"quickShortcut");
        s.PhoneExplained = Json::IsSet(root, L"phoneExplained");
        if (auto programs = root.Find(L"programs"))
            for (auto const& [agent, path] : programs->Members())
                if (auto text = path.AsString(); text && !text->empty()) s.Programs[agent] = *text;
        if (auto models = root.Find(L"models"))
            for (auto const& [agent, choice] : models->Members())
                if (auto model = Json::TextOf(choice, L"model"); !model.empty()) s.Models[agent] = { model, Json::TextOf(choice, L"effort") };
        if (auto chore = root.Find(L"choreModel"); chore && !Json::TextOf(*chore, L"model").empty())
            s.ChoreModel = { Json::TextOf(*chore, L"model"), Json::TextOf(*chore, L"effort") };
        if (auto modes = root.Find(L"permissionModes"))
            for (auto const& [agent, choice] : modes->Members())
                if (ModeChoice mode{ Json::TextOf(choice, L"new"), Json::TextOf(choice, L"continued") }; mode != ModeChoice{}) s.Modes[agent] = mode;
        if (auto board = root.Find(L"board"))
            for (auto const& each : board->Items())
                if (auto id = each.AsString(); id && !id->empty()) s.Board.push_back(*id);
        if (auto folders = root.Find(L"trustedFolders"))
            for (auto const& folder : folders->Items())
                if (auto path = folder.AsString(); path && !path->empty()) s.TrustedFolders.push_back(*path);
        if (auto folders = root.Find(L"recentFolders"))
            for (auto const& folder : folders->Items())
                if (auto path = folder.AsString(); path && !path->empty() && s.RecentFolders.size() < MostRecentFolders) s.RecentFolders.push_back(*path);
        return s;
    }

    Json::Value AppSettings::ToJson() const
    {
        auto root = Json::Value::MakeObject();
        root.Set(L"maxWorking", MaxWorking);
        root.Set(L"idleMinutes", IdleMinutes);
        root.Set(L"textPercent", TextSize);
        root.Set(L"theme", Theme);
        root.Set(L"navPaneWidth", NavPaneWidth);
        root.Set(L"changesWidth", ChangesWidth);
        root.Set(L"navCollapsed", NavCollapsed);
        root.Set(L"lastShown", LastShown);
        auto board = Json::Value::MakeArray();
        for (auto const& each : Board) board.Append(each);
        root.Set(L"board", board);
        root.Set(L"boardFree", BoardFree);
        root.Set(L"lastAgent", LastAgent);
        root.Set(L"showCommands", ShowCommands);
        root.Set(L"notifyNeedsYou", NotifyNeedsYou);
        root.Set(L"notifyDone", NotifyDone);
        root.Set(L"keepAwake", KeepAwake);
        root.Set(L"updateAgents", UpdateAgents);
        root.Set(L"showHeat", ShowHeat);
        root.Set(L"quickShortcut", QuickShortcut);
        root.Set(L"phoneExplained", PhoneExplained);
        auto programs = Json::Value::MakeObject();
        for (auto const& [agent, path] : Programs) programs.Set(agent, path);
        root.Set(L"programs", programs);
        auto models = Json::Value::MakeObject();
        for (auto const& [agent, choice] : Models)
        {
            auto each = Json::Value::MakeObject();
            each.Set(L"model", choice.Model);
            each.Set(L"effort", choice.Effort);
            models.Set(agent, each);
        }
        root.Set(L"models", models);
        if (!ChoreModel.Model.empty())
        {
            auto chore = Json::Value::MakeObject();
            chore.Set(L"model", ChoreModel.Model);
            chore.Set(L"effort", ChoreModel.Effort);
            root.Set(L"choreModel", chore);
        }
        auto modes = Json::Value::MakeObject();
        for (auto const& [agent, choice] : Modes)
        {
            auto each = Json::Value::MakeObject();
            each.Set(L"new", choice.New);
            each.Set(L"continued", choice.Continued);
            modes.Set(agent, each);
        }
        root.Set(L"permissionModes", modes);
        auto folders = Json::Value::MakeArray();
        for (auto const& folder : TrustedFolders) folders.Append(folder);
        root.Set(L"trustedFolders", folders);
        auto recent = Json::Value::MakeArray();
        for (auto const& folder : RecentFolders) recent.Append(folder);
        root.Set(L"recentFolders", recent);
        return root;
    }

    void AppSettings::Used(std::wstring const& folder)
    {
        std::erase_if(RecentFolders, [&](auto const& each) { return _wcsicmp(each.c_str(), folder.c_str()) == 0; });
        RecentFolders.insert(RecentFolders.begin(), folder);
        if (RecentFolders.size() > MostRecentFolders) RecentFolders.resize(MostRecentFolders);
    }

    bool AppSettings::Trusts(std::wstring_view folder) const
    {
        auto whole = [](std::wstring_view path)
        {
            std::wstring text(path);
            std::replace(text.begin(), text.end(), L'/', L'\\');
            while (!text.empty() && text.back() == L'\\') text.pop_back();
            return text + L"\\";
        };
        if (Central::Is(folder)) return true;
        auto asked = whole(folder);
        // Only a plain, full path: "C:\\Trusted\\..\\Other" is not in Trusted.
        if (asked.size() < 3 || asked.find(L"\\..\\") != std::wstring::npos || (asked[1] != L':' && !asked.starts_with(L"\\\\"))) return false;
        return std::any_of(TrustedFolders.begin(), TrustedFolders.end(), [&](std::wstring const& trusted)
        {
            auto root = whole(trusted);
            return root.size() > 1 && asked.size() >= root.size() && _wcsnicmp(asked.c_str(), root.c_str(), root.size()) == 0;
        });
    }
}
