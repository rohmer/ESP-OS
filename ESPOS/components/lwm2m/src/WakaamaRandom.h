#pragma once

// Include libc declarations before replacing the names. A bare compiler
// -Drand=... would also rename Windows' dllimport declarations and make the
// linker look for the private hook inside the CRT DLL.
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif
int espos_lwm2m_rand(void);
void espos_lwm2m_srand(unsigned value);
#ifdef __cplusplus
}
#endif

#define rand espos_lwm2m_rand
#define srand espos_lwm2m_srand
