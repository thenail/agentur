#pragma once

#include <string>
#include <vector>

namespace Agentur::Native::Files
{
    /// The files of a project, with "/" and from its folder: those that git
    /// knows or would, and without git all but what tools make or hide. Reads
    /// the disk and may run git, so not on the main thread.
    std::vector<std::wstring> List(std::wstring const& folder);
}
