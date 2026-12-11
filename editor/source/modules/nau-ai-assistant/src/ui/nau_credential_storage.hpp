// nau_credential_storage.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Thin wrapper over Windows Credential Manager (wincred). Used to keep the API
// key out of project files and QSettings.

#pragma once

#include <string>


// ** NauCredentialStorage

class NauCredentialStorage
{
public:
    static bool storeSecret(const std::string& target, const std::string& secret);
    static std::string readSecret(const std::string& target);
    static bool deleteSecret(const std::string& target);
};
