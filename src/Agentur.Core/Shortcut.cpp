#include "pch.h"
#include "Shortcut.h"
#include <windows.h>

namespace Agentur::Core
{
    std::optional<Shortcut> Shortcut::Of(unsigned modifiers, unsigned key)
    {
        modifiers &= MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN;
        bool plain = (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') || key == VK_SPACE;
        bool function = key >= VK_F1 && key <= VK_F24;
        if (!plain && !function) return std::nullopt;
        int held = 0;
        for (unsigned each : { MOD_CONTROL, MOD_ALT, MOD_SHIFT, MOD_WIN }) held += (modifiers & each) != 0;
        bool strong = (modifiers & (MOD_CONTROL | MOD_ALT | MOD_WIN)) != 0;
        // Ctrl+C is every program's, Alt+Space the window's menu.
        if (!strong || (plain && held < 2)) return std::nullopt;
        // Closes programs.
        if (key == VK_F4 && (modifiers & MOD_ALT)) return std::nullopt;
        return Shortcut{ modifiers, key };
    }

    std::optional<Shortcut> Shortcut::From(std::wstring_view text)
    {
        unsigned modifiers = 0, key = 0;
        while (!text.empty())
        {
            auto end = (std::min)(text.find(L'+'), text.size());
            auto part = text.substr(0, end);
            text.remove_prefix((std::min)(end + 1, text.size()));
            if (part == L"Ctrl") modifiers |= MOD_CONTROL;
            else if (part == L"Alt") modifiers |= MOD_ALT;
            else if (part == L"Shift") modifiers |= MOD_SHIFT;
            else if (part == L"Win") modifiers |= MOD_WIN;
            else if (key) return std::nullopt;
            else if (part == L"Space") key = VK_SPACE;
            else if (part.size() == 1) key = static_cast<unsigned>(part[0]);
            else if (part.size() <= 3 && part[0] == L'F') key = VK_F1 - 1 + static_cast<unsigned>(_wtoi(std::wstring(part.substr(1)).c_str()));
            else return std::nullopt;
        }
        return Of(modifiers, key);
    }

    std::wstring Shortcut::Text() const
    {
        std::wstring text;
        for (auto [flag, name] : { std::pair{ MOD_WIN, L"Win+" }, std::pair{ MOD_CONTROL, L"Ctrl+" }, std::pair{ MOD_ALT, L"Alt+" }, std::pair{ MOD_SHIFT, L"Shift+" } })
            if (Modifiers & flag) text += name;
        if (Key == VK_SPACE) return text + L"Space";
        if (Key >= VK_F1 && Key <= VK_F24) return text + L"F" + std::to_wstring(Key - VK_F1 + 1);
        return text + static_cast<wchar_t>(Key);
    }
}
