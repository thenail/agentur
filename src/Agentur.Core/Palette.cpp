#include "pch.h"
#include "Palette.h"

namespace Agentur::Core
{
    Palette const Palette::Midnight{
        .Dark = true,
        .Window = 0x24292EFF, .Side = 0x24292EFF, .Menu = 0x1F2428FF, .Card = 0x2F363DFF, .Code = 0x1F2428FF, .Hover = 0x6A737D26, .Selected = 0x6A737D4D, .Edge = 0x444D56FF,
        .Text = 0xE1E4E8FF, .Second = 0xA3ABB3FF, .Accent = 0xE879F9FF, .Button = 0xC026D3FF, .OnButton = 0xFFFFFFFF,
        .Good = 0x34D058FF, .Waiting = 0xFFAB70FF, .Bad = 0xF97583FF,
        .In = 0x28A74526, .InPart = 0x28A74533, .Out = 0xD73A4926, .OutPart = 0xD73A494A,
        .Keyword = 0xF97583FF, .String = 0x9ECBFFFF, .Comment = 0xA3ABB3FF, .Number = 0x79B8FFFF, .Function = 0xB392F0FF, .Variable = 0xFFAB70FF,
    };
    Palette const Palette::Daylight{
        .Dark = false,
        .Window = 0xFFFFFFFF, .Side = 0xF6F8FAFF, .Menu = 0xFFFFFFFF, .Card = 0xF6F8FAFF, .Code = 0xF6F8FAFF, .Hover = 0x818B981A, .Selected = 0x818B9826, .Edge = 0xD1D9E0FF,
        .Text = 0x1F2328FF, .Second = 0x59636EFF, .Accent = 0xA21CAFFF, .Button = 0xC026D3FF, .OnButton = 0xFFFFFFFF,
        .Good = 0x1A7F37FF, .Waiting = 0x9A6700FF, .Bad = 0xD1242FFF,
        .In = 0xDAFBE1FF, .InPart = 0xACEEBBFF, .Out = 0xFFEBE9FF, .OutPart = 0xFFCECBFF,
        .Keyword = 0xCF222EFF, .String = 0x0A3069FF, .Comment = 0x59636EFF, .Number = 0x0550AEFF, .Function = 0x6639BAFF, .Variable = 0x953800FF,
    };

    std::vector<std::pair<std::wstring, std::wstring>> Palette::Css() const
    {
        std::vector<std::pair<std::wstring, std::wstring>> all;
        for (auto const& [name, colour] : { std::pair{ L"--ground", Window }, { L"--menu", Menu }, { L"--text", Text }, { L"--second", Second }, { L"--third", Second },
                                            { L"--card", Card }, { L"--edge", Edge }, { L"--subtle", Hover }, { L"--code", Code },
                                            { L"--accent", Accent }, { L"--button", Button }, { L"--on-accent", OnButton },
                                            { L"--bad", Bad }, { L"--good", Good }, { L"--busy", Good },
                                            { L"--in", In }, { L"--in-part", InPart }, { L"--out", Out }, { L"--out-part", OutPart },
                                            { L"--kw", Keyword }, { L"--str", String }, { L"--com", Comment }, { L"--num", Number }, { L"--fn", Function },
                                            { L"--typ", Function }, { L"--var", Variable } })
        {
            wchar_t text[10];
            swprintf_s(text, L"#%08x", colour);
            all.emplace_back(name, text);
        }
        return all;
    }
}
