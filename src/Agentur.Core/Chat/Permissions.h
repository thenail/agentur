#pragma once

#include <functional>
#include <string>
#include <vector>
#include "Chat/Describe.h"

/// What the user has been asked for permission to, and answered: Settings ->
/// Permission history (DESIGN.md section 8).
namespace Agentur::Core::Chat
{
    struct Answered
    {
        long long Number{ 0 };
        std::wstring Conversation;
        double Time{ 0 };
        std::wstring Tool;
        /// What the tool was given.
        Json::Value Input;
        /// As the page sent it: "allow", "always", "deny"...
        std::wstring Answer;

        Json::Value ToJson() const;
        static Answered FromJson(Json::Value const& value);
    };

    /// A question or a form is answered as well, but allows nothing.
    bool IsPermission(std::wstring_view tool);

    /// By day, the latest first; as the page Chat\list.js has them.
    Json::Value PermissionGroups(std::vector<Answered> const& answers, std::function<Setting(std::wstring const& conversation)> const& settingOf, double now, std::wstring const& language);

    /// All of what was asked, as the card had it.
    Json::Value PermissionBlocks(Answered const& answered, Setting const& setting);
}
