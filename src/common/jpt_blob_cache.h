/* A per-user file of compiled shader blobs, valid only for one fingerprint (sources, entry points, compiler, flags and
 * the renderer's ABI). Written atomically; a file that is truncated, oversized, damaged or made for another fingerprint
 * is rejected whole and the shaders are compiled again. */
#ifndef JPT_BLOB_CACHE_H
#define JPT_BLOB_CACHE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JPT_BLOB_CACHE_MAX_BYTES ((size_t)32 << 20)
#define JPT_BLOB_CACHE_MAX_BLOBS 256u

typedef struct {
    const void* data;
    size_t size;
} jpt_blob_t;

typedef enum {
    JPT_BLOB_CACHE_OK,
    JPT_BLOB_CACHE_MISSING,
    JPT_BLOB_CACHE_UNREADABLE,
    JPT_BLOB_CACHE_TOO_LARGE,
    JPT_BLOB_CACHE_BAD_HEADER,
    JPT_BLOB_CACHE_OTHER_FINGERPRINT,
    JPT_BLOB_CACHE_DAMAGED,
    JPT_BLOB_CACHE_NO_MEMORY
} jpt_blob_cache_status_t;

const char* jpt_blob_cache_status_name(jpt_blob_cache_status_t s);

/* FNV-1a 64; seed 0 starts a new hash. */
uint64_t jpt_blob_cache_hash(uint64_t seed, const void* data, size_t n);

/* On JPT_BLOB_CACHE_OK, out[0..count) point into *storage, which the caller frees with free(). */
jpt_blob_cache_status_t jpt_blob_cache_load(const char* path, uint64_t fingerprint, unsigned count, jpt_blob_t* out,
                                            void** storage);
/* 1 when the file was replaced; the folder is created when missing. */
int jpt_blob_cache_save(const char* path, uint64_t fingerprint, const jpt_blob_t* blobs, unsigned count);

#ifdef __cplusplus
}
#endif

#endif
