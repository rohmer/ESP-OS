#pragma once

/* Run only against an isolated test image: this creates and deletes the
 * provider's standard TLS key roles. No application includes this test. */
#include "core_pkcs11.h"
#include "core_pkcs11_pal.h"
#include "core_pkcs11_config_defaults.h"
#include <cstdio>
#include <cstring>

inline bool espos_pkcs11_smoke()
{
    CK_FUNCTION_LIST_PTR api = nullptr;
    CK_SESSION_HANDLE session = 0;
    bool initialized = false;
    bool passed = false;
    CK_OBJECT_HANDLE public_key = 0, private_key = 0;
    CK_BYTE public_label[] = pkcs11configLABEL_DEVICE_PUBLIC_KEY_FOR_TLS;
    CK_BYTE private_label[] = pkcs11configLABEL_DEVICE_PRIVATE_KEY_FOR_TLS;
    const auto check = [](CK_RV actual, const char *operation) {
        if (actual != CKR_OK) std::printf("PKCS11 smoke failed %s: 0x%lx\n", operation, (unsigned long)actual);
        return actual == CKR_OK;
    };
    if (!check(C_GetFunctionList(&api), "function list") || !api) return false;
    do {
        if (!check(api->C_Initialize(nullptr), "initialize")) break;
        initialized = true;
        CK_SLOT_ID slot = 0; CK_ULONG slots = 1;
        if (!check(api->C_GetSlotList(CK_TRUE, &slot, &slots), "slot list") || slots != 1) break;
        if (!check(api->C_OpenSession(slot, CKF_SERIAL_SESSION | CKF_RW_SESSION, nullptr, nullptr, &session), "open session")) break;
        CK_BYTE random_a[32]{}, random_b[32]{};
        if (!check(api->C_GenerateRandom(session, random_a, sizeof random_a), "random A") ||
            !check(api->C_GenerateRandom(session, random_b, sizeof random_b), "random B") ||
            !std::memcmp(random_a, random_b, sizeof random_a)) break;

        CK_BBOOL yes = CK_TRUE;
        CK_KEY_TYPE ec = CKK_EC;
        CK_BYTE curve[] = pkcs11DER_ENCODED_OID_P256;
        CK_ATTRIBUTE pub[] = {
            {CKA_LABEL, public_label, sizeof public_label - 1},
            {CKA_EC_PARAMS, curve, sizeof curve},
            {CKA_VERIFY, &yes, sizeof yes},
            {CKA_KEY_TYPE, &ec, sizeof ec},
            {CKA_TOKEN, &yes, sizeof yes},
        };
        CK_ATTRIBUTE priv[] = {
            {CKA_LABEL, private_label, sizeof private_label - 1},
            {CKA_PRIVATE, &yes, sizeof yes},
            {CKA_SIGN, &yes, sizeof yes},
            {CKA_KEY_TYPE, &ec, sizeof ec},
            {CKA_TOKEN, &yes, sizeof yes},
        };
        CK_MECHANISM generate{CKM_EC_KEY_PAIR_GEN, nullptr, 0};
        if (!check(api->C_GenerateKeyPair(session, &generate, pub, sizeof pub / sizeof *pub,
                                        priv, sizeof priv / sizeof *priv, &public_key, &private_key), "P-256 key pair")) break;
        CK_MECHANISM sign{CKM_ECDSA, nullptr, 0};
        CK_BYTE signature[pkcs11ECDSA_P256_SIGNATURE_LENGTH]{};
        CK_ULONG signature_size = sizeof signature;
        if (!check(api->C_SignInit(session, &sign, private_key), "sign init") ||
            !check(api->C_Sign(session, random_a, sizeof random_a, signature, &signature_size), "sign") ||
            signature_size != sizeof signature) break;
        if (!check(api->C_VerifyInit(session, &sign, public_key), "verify init") ||
            !check(api->C_Verify(session, random_a, sizeof random_a, signature, signature_size), "verify")) break;
        random_a[0] ^= 1;
        if (!check(api->C_VerifyInit(session, &sign, public_key), "invalid verify init") ||
            api->C_Verify(session, random_a, sizeof random_a, signature, signature_size) == CKR_OK) break;

        CK_OBJECT_HANDLE pal_key = PKCS11_PAL_FindObject(private_label, sizeof private_label - 1);
        CK_BYTE_PTR saved = nullptr; CK_ULONG saved_size = 0; CK_BBOOL is_private = CK_FALSE;
        if (!pal_key || !check(PKCS11_PAL_GetObjectValue(pal_key, &saved, &saved_size, &is_private), "persistent key read")) break;
        CK_BYTE prior[256]{};
        const bool fits = saved_size > 0 && saved_size <= sizeof prior && is_private == CK_TRUE;
        if (fits) std::memcpy(prior, saved, saved_size);
        PKCS11_PAL_GetObjectValueCleanup(saved, saved_size);
        if (!fits) break;
        const auto prior_size = saved_size;
        if (!check(api->C_CloseSession(session), "close session")) break;
        session = 0;
        if (!check(api->C_Finalize(nullptr), "finalize") || !check(api->C_Initialize(nullptr), "reinitialize")) break;
        pal_key = PKCS11_PAL_FindObject(private_label, sizeof private_label - 1);
        if (!pal_key || !check(PKCS11_PAL_GetObjectValue(pal_key, &saved, &saved_size, &is_private), "reopened persistent key")) break;
        const bool identical = saved_size == prior_size && !std::memcmp(saved, prior, prior_size);
        PKCS11_PAL_GetObjectValueCleanup(saved, saved_size);
        std::memset(prior, 0, sizeof prior);
        if (!identical || !check(PKCS11_PAL_DestroyObject(pal_key), "persistent key delete")) break;
        const auto pal_public = PKCS11_PAL_FindObject(public_label, sizeof public_label - 1);
        if (!pal_public || !check(PKCS11_PAL_DestroyObject(pal_public), "persistent public delete")) break;
        if (PKCS11_PAL_FindObject(private_label, sizeof private_label - 1) ||
            PKCS11_PAL_FindObject(public_label, sizeof public_label - 1)) break;
        passed = true;
    } while (false);
    if (session) api->C_CloseSession(session);
    if (initialized) api->C_Finalize(nullptr);
    return passed;
}
