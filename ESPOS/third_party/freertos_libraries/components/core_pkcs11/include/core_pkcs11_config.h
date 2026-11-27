#ifndef ESPOS_CORE_PKCS11_CONFIG_H
#define ESPOS_CORE_PKCS11_CONFIG_H

#include <stdlib.h>
#include "freertos/FreeRTOS.h"

#define pkcs11configPKCS11_MALLOC malloc
#define pkcs11configPKCS11_FREE free
#define pkcs11configPAL_DESTROY_SUPPORTED 1
#define pkcs11configMAX_NUM_OBJECTS 8
#define pkcs11configMAX_SESSIONS 4

/* Override the upstream label macros in this file for application-specific
 * credential roles. No keys, certificates, PINs or cloud credentials are
 * provisioned merely by including the component. */
#endif
