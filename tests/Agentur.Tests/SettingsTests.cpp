#include "Test.h"
#include "Central.h"
#include "Settings.h"

#define NOMINMAX
#include <windows.h>

using Agentur::Core::AppSettings;
namespace Json = Agentur::Core::Json;

namespace
{
    std::wstring TempFile(wchar_t const* name)
    {
        wchar_t folder[MAX_PATH]{};
        GetTempPathW(MAX_PATH, folder);
        return std::wstring(folder) + L"agentur-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + name;
    }
}

TEST(Settings_SavedAndLoadedAreTheSame)
{
    AppSettings settings;
    settings.MaxWorking = 7;
    settings.IdleMinutes = 42;
    settings.NavPaneWidth = 333;
    settings.TextSize = 130;
    settings.Theme = L"C:\\Windows\\Resources\\Themes\\themeA.theme";
    settings.NavCollapsed = true;
    settings.ShowCommands = false;
    settings.LastShown = L"c14";
    settings.Board = { L"c3", L"c1" };
    settings.BoardFree = 1;
    settings.TrustedFolders = { L"C:\\Dev\\X" };
    settings.RecentFolders = { L"C:\\Dev\\X\\src", L"C:\\Dev\\X" };
    auto path = TempFile(L"settings.json");
    CHECK(settings.Save(path));
    CHECK(settings == AppSettings::Load(path));
    DeleteFileW(path.c_str());
}

TEST(Settings_AgenturTrustsItsOwnFolderForAllProjects)
{
    auto folder = Agentur::Core::Central::Folder();
    Agentur::Core::AppSettings settings;
    CHECK(!folder.empty() && settings.Trusts(folder) && settings.Trusts(folder + L"\\"));
    // And nothing around it.
    CHECK(!settings.Trusts(folder.substr(0, folder.find_last_of(L'\\'))) && !settings.Trusts(folder + L"2") && !settings.Trusts(folder + L"\\.."));
}

TEST(Settings_TrustCoversWhatIsInside)
{
    AppSettings settings;
    CHECK(!settings.Trusts(L"C:\\Dev"));
    settings.TrustedFolders = { L"C:\\Dev\\X" };
    for (auto folder : { L"C:\\Dev\\X", L"c:\\dev\\x\\", L"C:/Dev/X/src" }) CHECK(settings.Trusts(folder));
    for (auto folder : { L"C:\\Dev", L"C:\\Dev\\Xyz", L"C:\\Dev\\X\\..\\Y", L"", L"X", L"\\" }) CHECK(!settings.Trusts(folder));
}

TEST(Settings_TheLastFolderUsedIsFirst)
{
    AppSettings settings;
    for (auto folder : { L"C:\\A", L"C:\\B", L"c:\\a" }) settings.Used(folder);
    CHECK((std::vector<std::wstring>{ L"c:\\a", L"C:\\B" }) == settings.RecentFolders);
    for (int i = 0; i < 20; ++i) settings.Used(L"C:\\" + std::to_wstring(i));
    CHECK_EQ(AppSettings::MostRecentFolders, settings.RecentFolders.size());
    CHECK(settings.RecentFolders.front() == L"C:\\19");
}

TEST(Settings_MissingOrBrokenGivesDefaults)
{
    CHECK(AppSettings{} == AppSettings::Load(TempFile(L"none.json")));
    CHECK(AppSettings{} == AppSettings::FromJson(*Json::Parse(L"{\"maxWorking\":\"four\"}")));
    CHECK_EQ(200, AppSettings::FromJson(*Json::Parse(L"{\"textPercent\":90000}")).TextSize);
    CHECK_EQ(110, AppSettings::FromJson(*Json::Parse(L"{\"textPercent\":112}")).TextSize);
    // From when it was in pixels.
    CHECK_EQ(90, AppSettings::FromJson(*Json::Parse(L"{\"textSize\":13}")).TextSize);
    CHECK_EQ(100, AppSettings::FromJson(*Json::Parse(L"{\"textSize\":14}")).TextSize);
}

TEST(Settings_OutOfRangeIsBroughtInside)
{
    auto settings = AppSettings::FromJson(*Json::Parse(L"{\"maxWorking\":0,\"idleMinutes\":999999}"));
    CHECK_EQ(AppSettings::MinWorking, settings.MaxWorking);
    CHECK_EQ(AppSettings::MostIdleMinutes, settings.IdleMinutes);
}

TEST(Settings_KeepsTheModelsToStartWith)
{
    AppSettings settings;
    settings.Models[L"claude"] = { L"opus", L"high" };
    settings.Models[L"copilot"] = { L"gpt-5", L"" };
    CHECK(AppSettings::FromJson(settings.ToJson()) == settings);
    // An effort alone is no choice.
    CHECK(AppSettings::FromJson(*Json::Parse(L"{\"models\":{\"claude\":{\"effort\":\"high\"}}}")).Models.empty());
}

TEST(Settings_KeepsTheModesToStartWith)
{
    AppSettings settings;
    settings.Modes[L"claude"] = { L"acceptEdits", L"default" };
    settings.Modes[L"copilot"] = { L"", L"plan" };
    CHECK(AppSettings::FromJson(settings.ToJson()) == settings);
    // Neither chosen is no choice.
    CHECK(AppSettings::FromJson(*Json::Parse(L"{\"permissionModes\":{\"claude\":{\"new\":\"\"}}}")).Modes.empty());
}

TEST(Settings_KeepsTheModelForCommitAndSync)
{
    AppSettings settings;
    // Nothing chosen: Sonnet at low effort.
    CHECK(settings.Chore() == AppSettings::ChoreDefault());
    CHECK(AppSettings::FromJson(settings.ToJson()).ChoreModel == AppSettings::ModelChoice{});
    settings.ChoreModel = { L"haiku", L"" };
    auto again = AppSettings::FromJson(settings.ToJson());
    CHECK(again == settings);
    CHECK_EQ(std::wstring(L"haiku"), again.Chore().Model);
    CHECK(again.Chore().Effort.empty());
}

TEST(Settings_KeepsWhereProgramsAre)
{
    AppSettings settings;
    settings.Programs[L"claude"] = L"D:\\Tools\\claude.exe";
    CHECK(AppSettings::FromJson(settings.ToJson()) == settings);
}
