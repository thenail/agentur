#include "Test.h"
#include "Recording.h"
#include "Chat/Form.h"

// The form card (DESIGN.md section 8): what is asked for, and that nothing
// but a whole and proper answer is sent.

using namespace Agentur::Core;
using Chat::Form;
using Json::TextOf;
using Json::Value;
using Kind = Form::Field::Kind;

namespace
{
    Form Read(wchar_t const* properties, wchar_t const* more = L"")
    {
        return Form::Read(*Json::Parse(std::wstring(LR"({"requested_schema":{"type":"object","properties":)") + properties + L"}" + more + L"}"));
    }
    std::wstring Taken(Form const& form, wchar_t const* content)
    {
        auto taken = form.Take(*Json::Parse(std::wstring(L"{\"content\":") + content + L"}"));
        return taken ? Json::WriteCompact(*taken) : L"no";
    }
}

TEST(Form_KnowsEveryKindOfField)
{
    auto form = Read(LR"({"your_name":{"type":"string"},"n":{"type":"number"},"i":{"type":"integer","title":"People"},"b":{"type":"boolean"},
        "e":{"type":"string","enum":["a","b"],"enumNames":["First","Second"]},"o":{"type":"string","oneOf":[{"const":"x","title":"Ex"}]},
        "m":{"type":"array","items":{"type":"string","enum":["p","q"]}},"t":{"type":"array","items":{"anyOf":[{"const":"r","title":"Are"}]}}})");
    CHECK(!form.Unknown);
    CHECK_EQ(size_t(8), form.Fields.size());
    Kind kinds[]{ Kind::Text, Kind::Number, Kind::Integer, Kind::YesNo, Kind::Choice, Kind::Choice, Kind::Choices, Kind::Choices };
    for (size_t i = 0; i < 8; ++i) CHECK(form.Fields[i].Is == kinds[i]);
    CHECK_EQ(std::wstring(L"Your name"), form.Fields[0].Title);
    CHECK_EQ(std::wstring(L"People"), form.Fields[2].Title);
    CHECK_EQ(std::wstring(L"Second"), form.Fields[4].Options[1].Label);
    CHECK_EQ(std::wstring(L"Ex"), form.Fields[5].Options[0].Label);
    CHECK_EQ(std::wstring(L"Are"), form.Fields[7].Options[0].Label);
}

TEST(Form_OneItCannotShowCanOnlyBeDeclined)
{
    for (auto field : { LR"({"x":{"type":"object","properties":{}}})", LR"({"x":{"type":"array","items":{"type":"object"}}})", LR"({"x":{}})", LR"({"x":{"type":"null"}})",
                        LR"({"x":{"type":"string","enum":[]}})" })
    {
        auto form = Read(field);
        CHECK(form.Unknown);
        CHECK_EQ(std::wstring(L"no"), Taken(form, LR"({"x":"y"})"));
    }
}

TEST(Form_TakesOnlyWhatFits)
{
    auto form = Read(LR"({"name":{"type":"string","minLength":2,"maxLength":4},"people":{"type":"integer","minimum":1,"maximum":12},"size":{"type":"string","enum":["s","l"]},
        "kinds":{"type":"array","items":{"type":"string","enum":["a","b"]},"maxItems":1},"day":{"type":"string","format":"date"},"mail":{"type":"string","format":"email"},"ok":{"type":"boolean"}},"required":["name"])");
    CHECK_EQ(std::wstring(LR"({"name":"Anna"})"), Taken(form, LR"({"name":"Anna"})"));
    CHECK_EQ(std::wstring(LR"({"name":"Anna","people":3,"size":"l","kinds":["a"],"day":"2026-12-24","mail":"a@b.c","ok":false})"),
             Taken(form, LR"({"ok":false,"name":"Anna","people":3,"size":"l","kinds":["a"],"day":"2026-12-24","mail":"a@b.c"})"));
    // Left empty is left out; what nobody asked for is too.
    CHECK_EQ(std::wstring(LR"({"name":"Anna"})"), Taken(form, LR"({"name":"Anna","size":"","kinds":[],"people":null,"other":"x"})"));
    for (auto wrong : { LR"({})", LR"({"name":""})", LR"({"name":"A"})", LR"({"name":"Annas"})", LR"({"name":7})", LR"({"name":"Anna","people":0})", LR"({"name":"Anna","people":13})",
                        LR"({"name":"Anna","people":1.5})", LR"({"name":"Anna","people":"3"})", LR"({"name":"Anna","size":"m"})", LR"({"name":"Anna","kinds":["c"]})",
                        LR"({"name":"Anna","kinds":["a","b"]})", LR"({"name":"Anna","day":"24/12"})", LR"({"name":"Anna","mail":"me"})", LR"({"name":"Anna","ok":"yes"})", L"[]" })
        CHECK_EQ(std::wstring(L"no"), Taken(form, wrong));
}

TEST(Form_TheAgentsOwnQuestionTakesOtherWords)
{
    auto schema = LR"({"where":{"type":"string","enum":["here"]}})";
    CHECK_EQ(std::wstring(L"no"), Taken(Read(schema), LR"({"where":"there"})"));
    CHECK_EQ(std::wstring(LR"({"where":"there"})"), Taken(Read(schema, LR"(,"own":true)"), LR"({"where":"there"})"));
}

TEST(Form_ACardWithItsAnswerInWords)
{
    Chat::Item item;
    item.Id = L"x";
    item.Kind = Chat::Kind::Request;
    item.State = Chat::State::Open;
    item.Name = L"elicitation";
    item.Input = *Json::Parse(LR"({"mcp_server_name":"rooms","message":"Who?","requested_schema":{"properties":{"size":{"type":"string","enum":["l"],"enumNames":["Large"],"default":"l"},
        "ok":{"type":"boolean"},"bad":{"type":"integer","default":"x"}}}})");
    auto view = Chat::Describe(item, Recording::English());
    CHECK_EQ(std::wstring(L"Rooms asks for information"), TextOf(view, L"title"));
    CHECK_EQ(size_t(3), view.Find(L"fields")->Items().size());
    CHECK_EQ(std::wstring(L"l"), TextOf(view.Find(L"fields")->Items()[0], L"default"));
    CHECK(!view.Find(L"fields")->Items()[2].Find(L"default"));
    item.State = Chat::State::Done;
    item.Output = *Json::Parse(LR"({"choice":"accept","content":{"size":"l","ok":true}})");
    CHECK_EQ(std::wstring(LR"([{"name":"Size","text":"Large"},{"name":"Ok","text":"Yes"}])"), Json::WriteCompact(*Chat::Describe(item, Recording::English()).Find(L"answered")));
    // A link has no fields, and shows all of its address.
    item.State = Chat::State::Open;
    item.Input = *Json::Parse(LR"({"mcp_server_name":"rooms","message":"Sign in","mode":"url","url":"https://rooms.example/sign-in?a=1"})");
    view = Chat::Describe(item, Recording::English());
    CHECK(!view.Find(L"fields"));
    CHECK_EQ(std::wstring(L"https://rooms.example/sign-in?a=1"), TextOf(view, L"url"));
}
