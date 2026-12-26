#pragma once

#include <optional>
#include <string>

namespace Agentur::Native::Pictures
{
    /// By its name.
    bool IsPicture(std::wstring_view path);

    /// A copy of the picture among Agentur's own (AttachmentsDirectory), of a
    /// kind and a size that the agents take: what is larger they would only
    /// make smaller themselves, or refuse. Nothing when it is none.
    /// Not on the main thread.
    std::optional<std::wstring> Prepare(std::wstring const& path);

    /// A new name there, with this ending.
    std::wstring NewPath(wchar_t const* ending);
}
