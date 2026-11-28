/* The process's resource preparation workers (Graphics page: Async resource preparation). Started by the renderer
 * that uses them, on the guest thread; every caller falls back to doing the work itself when they are off. */
#ifndef JPT_RESOURCE_WORKERS_H
#define JPT_RESOURCE_WORKERS_H

#include "jpt_worker_pool.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 when workers run. Starting twice keeps the first pool. */
int rw_start(unsigned threads);
void rw_stop(void);
jpt_worker_pool_t* rw_pool(void);
unsigned rw_threads(void);

#ifdef __cplusplus
}
#endif

#endif
