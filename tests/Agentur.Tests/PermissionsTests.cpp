#include "Test.h"
#include "Recording.h"
#include "Chat/Permissions.h"
#include "Chat/Describe.h"
#include "Chat/Shorten.h"
#include "Times.h"

using namespace Agentur::Core;
using Json::TextOf;

TEST(Permissions_AreListedByDay)
{
    constexpr double Hour = 60 * 60 * 1000, now = 1'780'000'000'000;
    std::vector<Chat::Answered> all;
    auto add = [&](double ago, wchar_t const* tool, wchar_t const* input, wchar_t const* answer)
    {
        all.push_back({ static_cast<long long>(all.size() + 1), L"c1", now - ago, tool, Json::Parse(input).value(), answer });
    };
    add(0, L"Bash", LR"({"command":"npm test\nnpm run lint"})", L"allow");
    add(1, L"Edit", LR"({"file_path":"C:\\Dev\\Demo\\src\\a.cpp","old_string":"a","new_string":"b"})", L"deny");
    add(2, L"AskUserQuestion", L"{}", L"");
    add(48 * Hour, L"mcp__blender__get_scene", LR"({"name":"x"})", L"always");
    add(49 * Hour, L"ExitPlanMode", LR"({"plan":"# Do it"})", L"answered on another device");

    auto setting = Recording::English();
    setting.Folder = L"C:\\Dev\\Demo";
    auto groups = Chat::PermissionGroups(all, [&](std::wstring const&) { return setting; }, now, L"en-US");
    CHECK(groups.Items().size() >= 2);
    CHECK_EQ(std::wstring(L"Today"), TextOf(groups.Items()[0], L"name"));
    auto rows = groups.Items()[0].Find(L"rows")->Items();
    CHECK_EQ(size_t(2), rows.size());
    CHECK_EQ(std::wstring(L"npm test"), TextOf(rows[0], L"title").substr(0, 8));
    CHECK_EQ(L"Allowed \x00B7 " + Time::Clock(now), TextOf(rows[0], L"end"));
    CHECK_EQ(std::wstring(L"src\\a.cpp"), TextOf(rows[1], L"title"));
    CHECK(TextOf(rows[1], L"end").starts_with(L"Denied"));
    auto old = groups.Items()[1].Find(L"rows")->Items();
    CHECK_EQ(std::wstring(L"Blender \x00B7 Get scene"), TextOf(old[0], L"title"));
    CHECK(TextOf(old[0], L"end").starts_with(L"Allowed from now on"));

    // Opened, it is what the card had, with nothing of it as data.
    auto blocks = Json::WriteCompact(Chat::PermissionBlocks(all[1], setting));
    CHECK(blocks.find(L"\"diff\"") != std::wstring::npos && blocks.find(L"old_string") == std::wstring::npos);
    CHECK(Json::WriteCompact(Chat::Answered::FromJson(all[1].ToJson()).ToJson()) == Json::WriteCompact(all[1].ToJson()));
}

TEST(Permissions_LongOutputSaysWhatIsMissing)
{
    Chat::Item item;
    item.Kind = Chat::Kind::Activity;
    item.Name = L"Bash";
    item.Input = Json::Parse(LR"({"command":"type big.log"})").value();
    item.Text = std::wstring(Chat::MostOutput + 2048, L'x');
    CHECK(Chat::IsTooLong(item));
    auto view = Json::WriteCompact(Chat::Describe(Chat::Shortened(item), Recording::English()));
    CHECK(view.find(L"2.0 KB more was too long to keep") != std::wstring::npos);
}

TEST(Permissions_BypassAllowsOnlyOpenToolRequests)
{
    auto request = [](wchar_t const* name, Chat::State state = Chat::State::Open)
    {
        Chat::Item item;
        item.Kind = Chat::Kind::Request;
        item.Name = name;
        item.State = state;
        return item;
    };
    CHECK(Chat::IsOpenPermission(request(L"Bash")));
    CHECK(Chat::IsOpenPermission(request(L"mcp__blender__get_scene")));
    // Only the user can answer these, also in bypass.
    CHECK(!Chat::IsOpenPermission(request(L"AskUserQuestion")));
    CHECK(!Chat::IsOpenPermission(request(L"ExitPlanMode")));
    CHECK(!Chat::IsOpenPermission(request(L"elicitation")));
    // Answered already.
    CHECK(!Chat::IsOpenPermission(request(L"Bash", Chat::State::Done)));
    CHECK(!Chat::IsOpenPermission(request(L"Bash", Chat::State::Denied)));
    auto call = request(L"Bash");
    call.Kind = Chat::Kind::Activity;
    CHECK(!Chat::IsOpenPermission(call));
}
