#pragma once

#include <string>
#include <string_view>
#include <vector>
#include "Chat/Words.h"

/// "All projects": where conversations are that concern every project, or none
/// of them (DESIGN.md section 5). It is a project like the others, with an
/// empty folder of Agentur's own.
namespace Agentur::Core::Central
{
    std::wstring Folder();
    bool Is(std::wstring_view folder);
    /// The folder, when it is not there.
    bool Make();

    /// What a project is called: its folder, or "All projects". full: where
    /// that would be taken for the sum of them.
    std::wstring NameOf(std::wstring const& folder, Chat::Say const& say, bool full = false);

    /// What an agent that works there is told, with the folders of the user's
    /// projects.
    std::wstring About(std::vector<std::wstring> const& projects);
    /// The same for an agent that is not told when it starts but reads
    /// instructions from a folder. Writes them there.
    bool WriteRules(std::wstring const& folder, std::wstring const& about);
}
