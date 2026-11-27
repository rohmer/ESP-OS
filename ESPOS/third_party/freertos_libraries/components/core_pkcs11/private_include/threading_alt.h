#ifndef ESPOS_PKCS11_THREADING_ALT_H
#define ESPOS_PKCS11_THREADING_ALT_H
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
typedef struct {
    SemaphoreHandle_t handle;
} mbedtls_threading_mutex_t;
#endif
