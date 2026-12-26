#pragma once

#include <optional>
#include <string>

/// An agent's API key, when the user has given one, kept by Windows
/// Credential Manager under the user's Windows account (DESIGN.md section
/// 12) - never in Agentur's own files, its log or its messages. The user sees
/// it in Control Panel > Credential Manager as "Agentur:key:<agent>".
namespace Agentur::Native::Credentials
{
    /// False if Windows would not store it.
    bool Save(std::wstring const& agent, std::wstring const& key);
    std::optional<std::wstring> Read(std::wstring const& agent);
    void Remove(std::wstring const& agent);
}
