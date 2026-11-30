/* Host functions the guest calls through a vtable, at synthetic addresses nothing is committed to. */
#ifndef JPT_HOST_CODE_H
#define JPT_HOST_CODE_H

#include <stdint.h>

#include "recomp_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_HOST_CODE_BASE 0x0F000000u
#define JPT_HOST_CODE_MAX 64u

/* A guest VA for fn, or 0 when the table is full. */
uint32_t guest_host_code_register(recomp_func_t fn);
/* The host body at va, or NULL. */
recomp_func_t guest_host_code_find(uint32_t va);
void guest_host_code_reset(void);

#ifdef __cplusplus
}
#endif

#endif
