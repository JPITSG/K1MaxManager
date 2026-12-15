// SPDX-License-Identifier: GPL-2.0-or-later
// User-scoped persistent CNG signing. No export of private material and
// no key replacement. A missing key during a wireless update is an error.
#include "owner.h"
#include "k1_ota.h"
#include <cstdio>

OwnerKey::~OwnerKey() {
    if (key) call_NCryptFreeObject(key);
    if (provider) call_NCryptFreeObject(provider);
    if (library) FreeLibrary(library);
}

bool OwnerKey::check(SECURITY_STATUS status, const char *operation) {
    if (!status) return true;
    char line[160];
    snprintf(line, sizeof(line), "%s (Windows 0x%08lX)", operation, (unsigned long)status);
    error = line;
    return false;
}

bool OwnerKey::open(bool create) {
    // Resolve only for enrollment/signing. Missing CNG never disables USB
    // diagnostics or the other Bluetooth features. Load only from System32.
    library = LoadLibraryExW(L"ncrypt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) { error = "Windows key storage is unavailable."; return false; }
#define RESOLVE(fn) call_##fn = reinterpret_cast<decltype(call_##fn)>(reinterpret_cast<void *>(GetProcAddress(library,#fn))); \
                    if (!call_##fn) { error = "Missing Windows key operation " #fn; return false; }
    RESOLVE(NCryptFreeObject)
    RESOLVE(NCryptOpenStorageProvider)
    RESOLVE(NCryptOpenKey)
    RESOLVE(NCryptCreatePersistedKey)
    RESOLVE(NCryptSetProperty)
    RESOLVE(NCryptFinalizeKey)
    RESOLVE(NCryptGetProperty)
    RESOLVE(NCryptSignHash)
    RESOLVE(NCryptExportKey)
#undef RESOLVE
    // Retain the original key identifier across the Manager rename.
    static const wchar_t name[] = L"K1MaxUpdater.Keyboard.v1";
    if (!check(call_NCryptOpenStorageProvider(&provider, MS_KEY_STORAGE_PROVIDER, 0), "Cannot open Windows key storage")) return false;
    SECURITY_STATUS rc = call_NCryptOpenKey(provider, &key, name, 0, NCRYPT_SILENT_FLAG);
    if (rc == NTE_BAD_KEYSET || rc == NTE_NOT_FOUND) {
        if (!create) {
            error = "Use the Windows account that set up updates, or set up again via USB.";
            return false;
        }
        DWORD bits = 2048, usage = NCRYPT_ALLOW_SIGNING_FLAG, policy = 0;
        if (!check(call_NCryptCreatePersistedKey(provider, &key, NCRYPT_RSA_ALGORITHM, name, 0, 0), "Cannot create signing key") ||
            !check(call_NCryptSetProperty(key, NCRYPT_LENGTH_PROPERTY, (BYTE *)&bits, sizeof(bits), 0), "Cannot set RSA length") ||
            !check(call_NCryptSetProperty(key, NCRYPT_KEY_USAGE_PROPERTY, (BYTE *)&usage, sizeof(usage), 0), "Cannot restrict key usage") ||
            !check(call_NCryptSetProperty(key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&policy, sizeof(policy), 0), "Cannot restrict export") ||
            !check(call_NCryptFinalizeKey(key, NCRYPT_SILENT_FLAG), "Cannot finalize signing key")) return false;
    } else if (!check(rc, "Cannot open the update signing key")) return false;
    DWORD policy = 0, bytes = 0;
    if (!check(call_NCryptGetProperty(key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&policy, sizeof(policy), &bytes, 0),
               "Cannot check key export policy")) return false;
    if (bytes != sizeof(policy) || policy) {
        error = "Unexpected signing key export policy.";
        return false;
    }
    return true;
}

bool OwnerKey::sign(const uint8_t *header, uint8_t *signature) {
    BCRYPT_PKCS1_PADDING_INFO padding = {BCRYPT_SHA256_ALGORITHM};
    uint8_t digest[32];
    k1_sha256(header, 64, digest);
    DWORD written = 0;
    return check(call_NCryptSignHash(key, &padding, digest, sizeof(digest), signature, 256, &written,
                                NCRYPT_PAD_PKCS1_FLAG | NCRYPT_SILENT_FLAG), "Cannot sign keyboard update") && written == 256;
}

bool OwnerKey::enroll(uint8_t *image, size_t size) {
    if (!open(true)) return false;
    struct { BCRYPT_RSAKEY_BLOB header; uint8_t exponent[3], modulus[256]; } blob = {};
    DWORD bytes = 0;
    if (!check(call_NCryptExportKey(key, 0, BCRYPT_RSAPUBLIC_BLOB, nullptr, (BYTE *)&blob, sizeof(blob),
                               &bytes, NCRYPT_SILENT_FLAG), "Cannot read public key")) return false;
    auto signer = [](void *ctx, const uint8_t *h, uint8_t *s) { return static_cast<OwnerKey *>(ctx)->sign(h,s); };
    if (bytes != sizeof(blob.header)+259 || blob.header.Magic != BCRYPT_RSAPUBLIC_MAGIC || blob.header.BitLength != 2048 ||
        blob.header.cbPublicExp != 3 || memcmp(blob.exponent, "\x01\x00\x01", 3) || blob.header.cbModulus != 256 ||
        !k1_enroll(image, size, blob.modulus, signer, this)) {
        if (error.empty()) error = "Signing key or loader self-test failed. No flash started.";
        return false;
    }
    return true;
}
