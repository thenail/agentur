#include "pch.h"
#include "Native/Credentials.h"

#include <wincred.h>
#pragma comment(lib, "advapi32.lib")

namespace Agentur::Native::Credentials
{
    namespace
    {
        std::wstring Target(std::wstring const& agent)
        {
            // A test beside the user's own Agentur has keys of its own.
            auto test = GetEnvironmentVariableW(L"AGENTUR_DATA", nullptr, 0) > 1;
            return (test ? L"Agentur-test:key:" : L"Agentur:key:") + agent;
        }
    }

    bool Save(std::wstring const& agent, std::wstring const& key)
    {
        auto target = Target(agent);
        wchar_t user[] = L"API key";
        CREDENTIALW credential{};
        credential.Type = CRED_TYPE_GENERIC;
        credential.TargetName = target.data();
        credential.UserName = user;
        credential.CredentialBlobSize = static_cast<DWORD>(key.size() * sizeof(wchar_t));
        credential.CredentialBlob = reinterpret_cast<BYTE*>(const_cast<wchar_t*>(key.data()));
        // This user, this PC: not roamed to other machines.
        credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
        return CredWriteW(&credential, 0) != FALSE;
    }

    std::optional<std::wstring> Read(std::wstring const& agent)
    {
        PCREDENTIALW credential = nullptr;
        if (!CredReadW(Target(agent).c_str(), CRED_TYPE_GENERIC, 0, &credential)) return std::nullopt;
        std::wstring key(reinterpret_cast<wchar_t const*>(credential->CredentialBlob), credential->CredentialBlobSize / sizeof(wchar_t));
        SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
        CredFree(credential);
        if (key.empty()) return std::nullopt;
        return key;
    }

    void Remove(std::wstring const& agent) { CredDeleteW(Target(agent).c_str(), CRED_TYPE_GENERIC, 0); }
}
