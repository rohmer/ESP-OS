#include "core_pkcs11_config.h"
#include "core_pkcs11_config_defaults.h"
#include "core_pkcs11.h"
#include "core_pkcs11_pal.h"
#include "core_pkcs11_pal_utils.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>

/* One atomic NVS blob per upstream credential role. Existing NVS data is never
 * erased automatically, including when initialization reports a full store. */
static StaticSemaphore_t lock_storage;
static SemaphoreHandle_t storage_lock;
static portMUX_TYPE initialization_lock = portMUX_INITIALIZER_UNLOCKED;
static bool crypto_initialized;
void espos_pkcs11_crypto_platform_init(void);

static bool valid_handle(CK_OBJECT_HANDLE handle, CK_BBOOL *is_private)
{
    const char *ignored = NULL;
    return PAL_UTILS_HandleToFilename(handle, &ignored, is_private) == CKR_OK;
}

static CK_OBJECT_HANDLE label_handle(const CK_BYTE *label, CK_ULONG length)
{
    char terminated[pkcs11configMAX_LABEL_LENGTH + 1];
    const char *ignored = NULL;
    CK_OBJECT_HANDLE handle = 0;
    if (!label || !length || length > pkcs11configMAX_LABEL_LENGTH) return 0;
    /* PKCS #11 labels need not contain a terminator. Reject embedded nulls so
     * a different byte label cannot alias a configured credential role. */
    if (memchr(label, '\0', length)) {
        if (label[length - 1] != '\0' || memchr(label, '\0', length - 1)) return 0;
        --length;
    }
    if (!length) return 0;
    memcpy(terminated, label, length);
    terminated[length] = '\0';
    PAL_UTILS_LabelToFilenameHandle(terminated, &ignored, &handle);
    return handle;
}

static void object_key(CK_OBJECT_HANDLE handle, char key[32])
{
    snprintf(key, 32, "object_%lu", (unsigned long)handle);
}

CK_RV PKCS11_PAL_Initialize(void)
{
    portENTER_CRITICAL(&initialization_lock);
    if (!storage_lock) storage_lock = xSemaphoreCreateMutexStatic(&lock_storage);
    portEXIT_CRITICAL(&initialization_lock);
    if (!storage_lock || xSemaphoreTake(storage_lock, portMAX_DELAY) != pdTRUE) return CKR_CANT_LOCK;
    if (!crypto_initialized) {
        espos_pkcs11_crypto_platform_init();
        crypto_initialized = true;
    }
    const esp_err_t result = nvs_flash_init();
    xSemaphoreGive(storage_lock);
    return result == ESP_OK ? CKR_OK : CKR_DEVICE_ERROR;
}

CK_OBJECT_HANDLE PKCS11_PAL_SaveObject(CK_ATTRIBUTE_PTR label, CK_BYTE_PTR data, CK_ULONG size)
{
    if (!storage_lock || !label || !data || !size || size > 8192) return 0;
    CK_OBJECT_HANDLE handle = label_handle(label->pValue, label->ulValueLen);
    if (!handle || xSemaphoreTake(storage_lock, portMAX_DELAY) != pdTRUE) return 0;
    nvs_handle_t store;
    esp_err_t result = nvs_open("core_pkcs11", NVS_READWRITE, &store);
    if (result == ESP_OK) {
        char key[32]; object_key(handle, key);
        result = nvs_set_blob(store, key, data, size);
        if (result == ESP_OK) result = nvs_commit(store);
        nvs_close(store);
    }
    xSemaphoreGive(storage_lock);
    return result == ESP_OK ? handle : 0;
}

CK_OBJECT_HANDLE PKCS11_PAL_FindObject(CK_BYTE_PTR label, CK_ULONG length)
{
    if (!storage_lock) return 0;
    CK_OBJECT_HANDLE handle = label_handle(label, length);
    if (!handle || xSemaphoreTake(storage_lock, portMAX_DELAY) != pdTRUE) return 0;
    nvs_handle_t store;
    esp_err_t result = nvs_open("core_pkcs11", NVS_READONLY, &store);
    if (result == ESP_OK) {
        char key[32]; object_key(handle, key);
        size_t size = 0;
        result = nvs_get_blob(store, key, NULL, &size);
        if (!size) result = ESP_ERR_NVS_NOT_FOUND;
        nvs_close(store);
    }
    xSemaphoreGive(storage_lock);
    return result == ESP_OK ? handle : 0;
}

CK_RV PKCS11_PAL_GetObjectValue(CK_OBJECT_HANDLE handle, CK_BYTE_PTR *data, CK_ULONG_PTR size, CK_BBOOL *is_private)
{
    if (!data || !size || !is_private) return CKR_ARGUMENTS_BAD;
    *data = NULL; *size = 0;
    if (!storage_lock || !valid_handle(handle, is_private)) return CKR_KEY_HANDLE_INVALID;
    if (xSemaphoreTake(storage_lock, portMAX_DELAY) != pdTRUE) return CKR_CANT_LOCK;
    nvs_handle_t store;
    esp_err_t result = nvs_open("core_pkcs11", NVS_READONLY, &store);
    CK_RV status = CKR_KEY_HANDLE_INVALID;
    if (result == ESP_OK) {
        char key[32]; object_key(handle, key);
        size_t length = 0;
        result = nvs_get_blob(store, key, NULL, &length);
        if (result == ESP_OK && length && length <= 8192) {
            *data = malloc(length);
            if (!*data) status = CKR_DEVICE_MEMORY;
            else if (nvs_get_blob(store, key, *data, &length) != ESP_OK) {
                PKCS11_PAL_GetObjectValueCleanup(*data, length); *data = NULL;
                status = CKR_DEVICE_ERROR;
            } else { *size = length; status = CKR_OK; }
        }
        nvs_close(store);
    }
    xSemaphoreGive(storage_lock);
    return status;
}

void PKCS11_PAL_GetObjectValueCleanup(CK_BYTE_PTR data, CK_ULONG size)
{
    if (data) {
        volatile unsigned char *bytes = data;
        while (size--) *bytes++ = 0;
        free(data);
    }
}

CK_RV PKCS11_PAL_DestroyObject(CK_OBJECT_HANDLE handle)
{
    CK_BBOOL ignored;
    if (!storage_lock || !valid_handle(handle, &ignored)) return CKR_OBJECT_HANDLE_INVALID;
    if (xSemaphoreTake(storage_lock, portMAX_DELAY) != pdTRUE) return CKR_CANT_LOCK;
    nvs_handle_t store;
    esp_err_t result = nvs_open("core_pkcs11", NVS_READWRITE, &store);
    if (result == ESP_OK) {
        char key[32]; object_key(handle, key);
        result = nvs_erase_key(store, key);
        if (result == ESP_OK) result = nvs_commit(store);
        nvs_close(store);
    }
    xSemaphoreGive(storage_lock);
    return result == ESP_OK ? CKR_OK : CKR_OBJECT_HANDLE_INVALID;
}
