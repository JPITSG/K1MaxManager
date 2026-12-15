// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <ncrypt.h>
#include <string>
#include <cstdint>

class OwnerKey {
    HMODULE library = nullptr;
    decltype(&::NCryptFreeObject) call_NCryptFreeObject = nullptr;
    decltype(&::NCryptOpenStorageProvider) call_NCryptOpenStorageProvider = nullptr;
    decltype(&::NCryptOpenKey) call_NCryptOpenKey = nullptr;
    decltype(&::NCryptCreatePersistedKey) call_NCryptCreatePersistedKey = nullptr;
    decltype(&::NCryptSetProperty) call_NCryptSetProperty = nullptr;
    decltype(&::NCryptFinalizeKey) call_NCryptFinalizeKey = nullptr;
    decltype(&::NCryptGetProperty) call_NCryptGetProperty = nullptr;
    decltype(&::NCryptSignHash) call_NCryptSignHash = nullptr;
    decltype(&::NCryptExportKey) call_NCryptExportKey = nullptr;
    NCRYPT_PROV_HANDLE provider = 0;
    NCRYPT_KEY_HANDLE key = 0;
    bool check(SECURITY_STATUS status, const char *operation);
public:
    OwnerKey() = default;
    OwnerKey(const OwnerKey &) = delete;
    ~OwnerKey();
    std::string error;
    bool open(bool create);
    bool sign(const uint8_t *header, uint8_t *signature);
    bool enroll(uint8_t *image, size_t size);
};
