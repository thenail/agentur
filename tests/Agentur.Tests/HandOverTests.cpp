#include "Test.h"
#include "Recording.h"
#include "Chat/HandOver.h"

using namespace Agentur::Core;
using namespace Agentur::Core::Chat;

namespace
{
    Item Of(Kind kind, std::wstring text)
    {
        Item item;
        item.Kind = kind;
        item.Text = std::move(text);
        return item;
    }
    Item Changed(wchar_t const* file)
    {
        auto item = Of(Kind::Activity, L"The file was written.");
        item.Name = L"Write";
        item.Input = Json::Value::MakeObject();
        item.Input.Set(L"file_path", file);
        return item;
    }
    bool Has(std::wstring const& text, wchar_t const* part) { return text.find(part) != std::wstring::npos; }
}

TEST(HandOver_TellsWhatWasSaid)
{
    auto setting = Recording::English();
    setting.Folder = L"C:\\Dev\\Garden";
    CHECK(HandOver().Text(setting).empty());

    auto helper = Of(Kind::Answer, L"what a sub-agent said");
    helper.Parent = L"task";
    HandOver over;
    over.Take({ Of(Kind::User, L"Draw the beds\n"), Of(Kind::Answer, L"Let me look."), Changed(L"C:\\Dev\\Garden\\src\\beds.js"), helper });
    // The rest came later.
    over.Take({ Changed(L"c:\\dev\\garden\\src\\beds.js"), Changed(L"C:\\Dev\\Garden\\plan.md"), Of(Kind::Answer, L"They are drawn."),
                Of(Kind::User, L"<system-reminder>x</system-reminder>And to scale?"), Of(Kind::Answer, L"Yes.") });
    CHECK_EQ(L"This continues a conversation with " + setting.Names.Agent + L" in the same folder. This is what was said:\n\n"
             L"Me: Draw the beds\n\n" + setting.Names.Agent + L": They are drawn.\n\nMe: And to scale?\n\n" + setting.Names.Agent + L": Yes.\n\n"
             L"Files changed so far: src\\beds.js, plan.md\n\n", over.Text(setting));
}

TEST(HandOver_LeavesOutTheMiddle)
{
    auto setting = Recording::English();
    HandOver over;
    for (int i = 1; i <= 200; ++i)
        over.Take({ Of(Kind::User, L"Question " + std::to_wstring(i) + L"."), Of(Kind::Answer, std::to_wstring(i) + std::wstring(i % 2 ? 9000 : 500, L'x')) });
    auto text = over.Text(setting);
    CHECK(Has(text, L"Question 1.") && Has(text, L"Question 200.") && Has(text, L"Question 199.") && !Has(text, L"Question 100."));
    CHECK(Has(text, L"\n\n\x2026\n\n"));
    CHECK_RANGE(HandOver::Most / 2, HandOver::Most + 400, text.size());
}
