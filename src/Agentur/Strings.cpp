#include "pch.h"
#include "Strings.h"
#include "Central.h"
#include "Chat/Describe.h"
#include "CommandLine.h"
#include "Trace.h"

#include <winrt/Microsoft.Windows.ApplicationModel.Resources.h>
#include <winrt/Microsoft.Windows.Globalization.h>

namespace Agentur::Strings
{
    namespace
    {
        using winrt::Microsoft::Windows::ApplicationModel::Resources::ResourceLoader;

        /// One loader for the process. It reads Agentur.pri beside the
        /// exe, which the build compiles from the .resw files.
        ResourceLoader const& Loader()
        {
            static ResourceLoader loader = []
            {
                try
                {
                    return ResourceLoader();
                }
                catch (winrt::hresult_error const& e)
                {
                    Trace::Log(L"strings: no resource file (" + std::wstring(e.message()) + L")");
                    return ResourceLoader{ nullptr };
                }
            }();
            return loader;
        }
    }

    void UseDisplayLanguage()
    {
        // The language Windows' own menus are in. Left alone, the resources
        // would follow the preferred-language list instead, which can differ
        // (English Windows, Swedish list) and leave the app looking foreign
        // next to everything else. Where there is no translation, the list
        // and then English are still the fallbacks.
        //
        // --lang=de: another language, for checking a translation without
        // switching the whole machine.
        auto language = CommandLine::Value(L"--lang");
        if (!language)
        {
            wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
            if (LCIDToLocaleName(GetUserDefaultUILanguage(), name, LOCALE_NAME_MAX_LENGTH, 0) > 0)
                language = name;
        }
        if (language)
        {
            Trace::Log(L"language: " + *language);
            winrt::Microsoft::Windows::Globalization::ApplicationLanguages::PrimaryLanguageOverride(*language);
        }
    }

    std::wstring Language()
    {
        return std::wstring(winrt::Microsoft::Windows::Globalization::ApplicationLanguages::PrimaryLanguageOverride());
    }

    std::wstring Get(wchar_t const* key)
    {
        if (auto const& loader = Loader())
        {
            try
            {
                auto value = loader.GetString(key);
                if (!value.empty())
                    return std::wstring(value);
            }
            catch (winrt::hresult_error const&)
            {
            }
        }

        Trace::Log(std::wstring(L"strings: missing ") + key);
        return key;
    }

    std::wstring Format(wchar_t const* key, std::initializer_list<std::wstring_view> args)
    {
        auto text = Get(key);

        // In one go: what is put in may itself hold a {1}.
        std::wstring out;
        for (size_t at = 0; at < text.size(); ++at)
        {
            size_t index = text[at] == L'{' && at + 2 < text.size() && text[at + 2] == L'}' ? static_cast<size_t>(text[at + 1] - L'0') : args.size();
            if (index < args.size())
            {
                out += *(args.begin() + index);
                at += 2;
            }
            else out += text[at];
        }
        return out;
    }

    std::wstring Project(std::wstring const& folder, bool full)
    {
        return Core::Central::NameOf(folder, [](wchar_t const* key, std::initializer_list<std::wstring_view> values) { return Format(key, values); }, full);
    }

    std::wstring Effort(std::wstring const& level)
    {
        constexpr std::pair<wchar_t const*, wchar_t const*> known[]{ { L"low", L"EffortLow" }, { L"medium", L"EffortMedium" },
            { L"high", L"EffortHigh" }, { L"xhigh", L"EffortXhigh" }, { L"max", L"EffortMax" } };
        for (auto const& [value, key] : known)
            if (level == value) return Get(key);
        return Core::Chat::Humanize(level);
    }

    std::wstring Mode(std::wstring const& value, std::wstring const& name)
    {
        constexpr std::pair<wchar_t const*, wchar_t const*> known[]{ { L"default", L"ModeManual" }, { L"acceptEdits", L"ModeEdits" },
            { L"plan", L"ModePlan" }, { L"auto", L"ModeAuto" }, { L"bypassPermissions", L"ModeBypass" } };
        for (auto const& [mode, key] : known)
            if (value == mode) return Get(key);
        return name.empty() ? Core::Chat::Humanize(value) : name;
    }
}
