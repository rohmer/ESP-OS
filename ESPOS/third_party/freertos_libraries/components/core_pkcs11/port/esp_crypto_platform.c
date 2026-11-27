#include "mbedtls/threading.h"
#include "mbedtls/entropy.h"
#include "entropy_poll.h"
#include "esp_random.h"

static void mutex_init(mbedtls_threading_mutex_t *mutex)
{
    mutex->handle = xSemaphoreCreateMutex();
}

static void mutex_free(mbedtls_threading_mutex_t *mutex)
{
    if (mutex->handle) vSemaphoreDelete(mutex->handle);
    mutex->handle = NULL;
}

static int mutex_lock(mbedtls_threading_mutex_t *mutex)
{
    if (!mutex || !mutex->handle) return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
    return xSemaphoreTake(mutex->handle, portMAX_DELAY) == pdTRUE ? 0 : MBEDTLS_ERR_THREADING_MUTEX_ERROR;
}

static int mutex_unlock(mbedtls_threading_mutex_t *mutex)
{
    if (!mutex || !mutex->handle) return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
    return xSemaphoreGive(mutex->handle) == pdTRUE ? 0 : MBEDTLS_ERR_THREADING_MUTEX_ERROR;
}

void espos_pkcs11_crypto_platform_init(void)
{
    mbedtls_threading_set_alt(mutex_init, mutex_free, mutex_lock, mutex_unlock);
}

/* Same hardware entropy source used by the ESP-IDF crypto port. Applications
 * generating credentials must satisfy ESP-IDF's hardware RNG prerequisites. */
int mbedtls_hardware_poll(void *context, unsigned char *output, size_t length, size_t *written)
{
    (void)context;
    if ((!output && length) || !written) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    esp_fill_random(output, length);
    *written = length;
    return 0;
}
