#include "pch.h"
#include "Phone.h"
#include "Link.h"
#include "Services.h"
#include "Strings.h"
#include "Trace.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;

namespace Agentur::Phone
{
    bool IsCommand(std::wstring const& text) { return text == L"/rc" || text == L"/remote-control"; }

    fire_and_forget SetAsync(Services& services, XamlRoot root, ElementTheme theme, std::wstring id, bool on)
    {
        if (on && !services.Settings.PhoneExplained)
        {
            StackPanel all;
            all.Spacing(16);
            TextBlock text;
            text.Text(Strings::Format(L"PhoneText", { L"\n" }));
            text.TextWrapping(TextWrapping::Wrap);
            all.Children().Append(text);
            CheckBox awake;
            awake.Content(box_value(Strings::Get(L"PhoneAwake")));
            awake.IsChecked(services.Settings.KeepAwake);
            all.Children().Append(awake);
            ContentDialog dialog;
            dialog.XamlRoot(root);
            dialog.RequestedTheme(theme);
            dialog.Title(box_value(Strings::Get(L"PhoneAsk")));
            dialog.Content(all);
            dialog.PrimaryButtonText(Strings::Get(L"PhoneYes"));
            dialog.CloseButtonText(Strings::Get(L"Cancel"));
            dialog.DefaultButton(ContentDialogButton::Close);
            try
            {
                if (co_await dialog.ShowAsync() != ContentDialogResult::Primary) co_return;
            }
            catch (hresult_error const& e)
            {
                // Another question is on the screen.
                Trace::Log(L"phone: could not ask: " + std::wstring(e.message()));
                co_return;
            }
            services.Settings.PhoneExplained = true;
            services.Settings.KeepAwake = unbox_value_or<bool>(awake.IsChecked(), false);
            services.SaveSettings();
        }
        auto message = Link::Make(Link::Type::SetPhone);
        message.Set(L"id", id);
        message.Set(L"on", on);
        services.Send(message);
    }
}
