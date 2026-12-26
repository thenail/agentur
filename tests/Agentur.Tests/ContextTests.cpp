#include "Test.h"
#include "Recording.h"
#include "Chat/Context.h"
#include "Times.h"

using namespace Agentur::Core;

namespace
{
    constexpr double Minute = 60'000;
    Json::Value Usage(std::wstring const& json) { return *Json::Parse(json); }

    Chat::Context Large(int lifetime)
    {
        Chat::Context context;
        context.Room = 1'000'000;
        context.Take(Usage(L"{\"input_tokens\":10,\"cache_read_input_tokens\":419000,\"cache_creation_input_tokens\":900,\"output_tokens\":90,\"cache_creation\":{\"ephemeral_1h_input_tokens\":" +
                           std::to_wstring(lifetime == 60 ? 900 : 0) + L",\"ephemeral_5m_input_tokens\":" + std::to_wstring(lifetime == 5 ? 900 : 0) + L"}}"),
                     1'000'000 * Minute);
        return context;
    }
    Chat::ContextWords After(Chat::Context const& context, double minutes)
    {
        return Chat::Tell(context, context.At + minutes * Minute, Recording::English().Say);
    }
}

TEST(Context_CountsTheLastRequest)
{
    auto context = Large(60);
    CHECK_EQ(context.Used, 420000.0);
    CHECK_EQ(context.Lifetime, 60);
    CHECK_EQ(Chat::Tell(context, context.At, Recording::English().Say).Percent, 42);

    // Several requests in one reply: only the last holds everything.
    context.Take(Usage(LR"({"input_tokens":999999,"iterations":[{"input_tokens":5},{"input_tokens":100,"output_tokens":7}]})"), 5);
    CHECK_EQ(context.Used, 107.0);
    // Nothing written says nothing about how long it lives.
    CHECK_EQ(context.Lifetime, 60);
    context.Take(Usage(LR"({"input_tokens":0,"output_tokens":0})"), 9);
    CHECK_EQ(context.At, 5.0);
    CHECK(Chat::Context::FromJson(context.ToJson()).Used == 107.0);
}

TEST(Context_MinutesUntilTheCacheExpires)
{
    auto hour = Large(60);
    CHECK_EQ(After(hour, 0).Left, std::wstring(L"60m"));
    CHECK_EQ(After(hour, 47.5).Left, std::wstring(L"13m"));
    CHECK(After(hour, 59).Warm);
    // No "0m": that it has expired is all there is to tell.
    CHECK(After(hour, 61).Left.empty() && !After(hour, 61).Warm);
    CHECK_EQ(After(hour, 61).Until, Recording::English().Say(L"CacheExpired", {}));

    auto five = Large(5);
    CHECK_EQ(After(five, 3).Left, std::wstring(L"2m"));
    CHECK(After(Large(0), 1).Left.empty() && After(Large(0), 1).Until.empty());
    // Little to read again: changing the model has no price worth a word.
    five.Used = 40'000;
    CHECK(!After(five, 3).Warm);
}

TEST(Context_NoRingWithoutARoom)
{
    auto context = Large(60);
    context.Room = 0;
    CHECK_EQ(Chat::Tell(context, context.At, Recording::English().Say).Percent, -1);
    context.Room = 200'000;
    context.Forget();
    auto words = Chat::Tell(context, 5, Recording::English().Say);
    CHECK_EQ(words.Percent, 0);
    CHECK(words.Amount.empty());
}

TEST(Times_AreRead)
{
    CHECK_EQ(Time::Parse(L"1970-01-02T00:00:01.500Z"), 86401500.0);
    CHECK_EQ(Time::Parse(L"2026-12-25T21:14:05Z"), 1798233245000.0);
    CHECK_EQ(Time::Parse(L"yesterday"), 0.0);
    auto say = Recording::English().Say;
    auto now = Time::Parse(L"2026-12-25T12:00:00Z");
    constexpr double day = 24 * 60 * Minute;
    CHECK_EQ(Time::Ago(now, now, say, L"en-US"), Time::Clock(now));
    CHECK_EQ(Time::Ago(now - day, now, say, L"en-US"), std::wstring(L"Yesterday"));
    CHECK_EQ(Time::Ago(now - 3 * day, now, say, L"en-US"), std::wstring(L"Tuesday"));
    CHECK_EQ(Time::Ago(now - 3 * day, now, say, L"sv-SE"), std::wstring(L"Tisdag"));
    CHECK(Time::Ago(now - 40 * day, now, say, L"en-US").find(L"15") != std::wstring::npos);
    CHECK(Time::Ago(0, now, say, L"en-US").empty());
    CHECK_EQ(Time::Short(now - 59'000, now, say), std::wstring(L"now"));
    CHECK_EQ(Time::Short(now + day, now, say), std::wstring(L"now"));
    CHECK_EQ(Time::Short(now - 59 * Minute, now, say), std::wstring(L"59m"));
    CHECK_EQ(Time::Short(now - 60 * Minute, now, say), std::wstring(L"1h"));
    CHECK_EQ(Time::Short(now - 6 * day, now, say), std::wstring(L"6d"));
    CHECK_EQ(Time::Short(now - 15 * day, now, say), std::wstring(L"2w"));
    CHECK_EQ(Time::Short(now - 800 * day, now, say), std::wstring(L"2y"));
    CHECK(Time::Short(0, now, say).empty());
}
