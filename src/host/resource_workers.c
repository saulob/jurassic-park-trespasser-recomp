#include "resource_workers.h"

#include "ddraw/d3d_translate.h"

static jpt_worker_pool_t* s_pool;

int rw_start(unsigned threads) {
    jpt_wp_config_t cfg;
    if (s_pool) return 1;
    d3dt_prepare_tables();
    cfg.threads = threads;
    cfg.max_jobs = JPT_WP_MAX_JOBS;
    s_pool = jpt_wp_create(&cfg);
    return s_pool != NULL;
}

void rw_stop(void) {
    jpt_wp_destroy(s_pool);
    s_pool = NULL;
}

jpt_worker_pool_t* rw_pool(void) { return s_pool; }

unsigned rw_threads(void) { return jpt_wp_threads(s_pool); }
