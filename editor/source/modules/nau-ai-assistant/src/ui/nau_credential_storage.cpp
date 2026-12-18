// nau_credential_storage.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_credential_storage.hpp"

#include <windows.h>
#include <wincred.h>

#include <QString>


namespace
{
    std::wstring toWide(const std::string& value)
    {
        return QString::fromUtf8(value.data(), static_cast<int>(value.size())).toStdWString();
    }
}  // namespace


// ** NauCredentialStorage

bool NauCredentialStorage::storeSecret(const std::string& target, const std::string& secret)
{
    const std::wstring targetWide = toWide(target);

    CREDENTIALW credential = {};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<LPWSTR>(targetWide.c_str());
    credential.CredentialBlobSize = static_cast<DWORD>(secret.size());
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(secret.data()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;

    return CredWriteW(&credential, 0) == TRUE;
}

std::string NauCredentialStorage::readSecret(const std::string& target)
{
    const std::wstring targetWide = toWide(target);

    PCREDENTIALW credential = nullptr;
    if (CredReadW(targetWide.c_str(), CRED_TYPE_GENERIC, 0, &credential) != TRUE) {
        return {};
    }

    std::string result;
    if (credential->CredentialBlob != nullptr && credential->CredentialBlobSize > 0) {
        result.assign(reinterpret_cast<char*>(credential->CredentialBlob), credential->CredentialBlobSize);
    }
    CredFree(credential);
    return result;
}

bool NauCredentialStorage::deleteSecret(const std::string& target)
{
    const std::wstring targetWide = toWide(target);
    return CredDeleteW(targetWide.c_str(), CRED_TYPE_GENERIC, 0) == TRUE;
}
