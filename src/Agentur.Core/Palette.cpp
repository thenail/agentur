#include "pch.h"
#include "Palette.h"

namespace Agentur::Core
{
    Palette const Palette::Midnight{
        .Dark = true,
        .Window = 0x0D1117FF, .Side = 0x010409FF, .Menu = 0x010409FF, .Card = 0x151B23FF, .Hover = 0x656C7633, .Selected = 0x656C7640, .Edge = 0x3D444DFF,
        .Text = 0xF0F6FCFF, .Second = 0x9198A1FF, .Accent = 0x4493F8FF, .Button = 0x1F6FEBFF, .OnButton = 0xFFFFFFFF,
        .Good = 0x3FB950FF, .Waiting = 0xD29922FF, .Bad = 0xF85149FF,
        .In = 0x2EA04326, .InPart = 0x2EA0433A, .Out = 0xF851491A, .OutPart = 0xF851494A,
        .Keyword = 0xFF7B72FF, .String = 0xA5D6FFFF, .Comment = 0x9198A1FF, .Number = 0x79C0FFFF, .Function = 0xD2A8FFFF, .Variable = 0xFFA657FF,
    };
    Palette const Palette::Daylight{
        .Dark = false,
        .Window = 0xFFFFFFFF, .Side = 0xF6F8FAFF, .Menu = 0xFFFFFFFF, .Card = 0xF6F8FAFF, .Hover = 0x818B981A, .Selected = 0x818B9826, .Edge = 0xD1D9E0FF,
        .Text = 0x1F2328FF, .Second = 0x59636EFF, .Accent = 0x0969DAFF, .Button = 0x0969DAFF, .OnButton = 0xFFFFFFFF,
        .Good = 0x1A7F37FF, .Waiting = 0x9A6700FF, .Bad = 0xD1242FFF,
        .In = 0xDAFBE1FF, .InPart = 0xACEEBBFF, .Out = 0xFFEBE9FF, .OutPart = 0xFFCECBFF,
        .Keyword = 0xCF222EFF, .String = 0x0A3069FF, .Comment = 0x59636EFF, .Number = 0x0550AEFF, .Function = 0x6639BAFF, .Variable = 0x953800FF,
    };

    std::vector<std::pair<std::wstring, std::wstring>> Palette::Css() const
    {
        std::vector<std::pair<std::wstring, std::wstring>> all;
        for (auto const& [name, colour] : { std::pair{ L"--ground", Window }, { L"--menu", Menu }, { L"--text", Text }, { L"--second", Second }, { L"--third", Second },
                                            { L"--card", Card }, { L"--edge", Edge }, { L"--subtle", Hover }, { L"--code", Card },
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
