#include "jpt_blob_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jpt_fs.h"

#define MAGIC 0x4253504Au /* "JPSB" */
#define VERSION 1u

/* Little-endian on every supported target; the header is written field by field so padding never reaches the file. */
typedef struct {
    uint32_t magic, version, count, reserved;
    uint64_t fingerprint;
} header_t;

#define HEADER_BYTES 24u

const char* jpt_blob_cache_status_name(jpt_blob_cache_status_t s) {
    switch (s) {
    case JPT_BLOB_CACHE_OK: return "loaded";
    case JPT_BLOB_CACHE_MISSING: return "no cache file";
    case JPT_BLOB_CACHE_UNREADABLE: return "unreadable";
    case JPT_BLOB_CACHE_TOO_LARGE: return "too large";
    case JPT_BLOB_CACHE_BAD_HEADER: return "not a shader cache of this version";
    case JPT_BLOB_CACHE_OTHER_FINGERPRINT: return "made for other shaders, compiler or renderer version";
    case JPT_BLOB_CACHE_DAMAGED: return "damaged";
    case JPT_BLOB_CACHE_NO_MEMORY: return "out of memory";
    }
    return "unknown";
}

uint64_t jpt_blob_cache_hash(uint64_t seed, const void* data, size_t n) {
    const unsigned char* p = (const unsigned char*)data;
    uint64_t h = seed ? seed : 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static void put32(unsigned char* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i));
}

static void put64(unsigned char* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (8 * i));
}

static uint32_t get32(const unsigned char* p) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

static uint64_t get64(const unsigned char* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

jpt_blob_cache_status_t jpt_blob_cache_load(const char* path, uint64_t fingerprint, unsigned count, jpt_blob_t* out,
                                            void** storage) {
    FILE* f;
    long end;
    size_t size, table, pos;
    unsigned char* buf;
    *storage = NULL;
    if (!path || !path[0] || !count || count > JPT_BLOB_CACHE_MAX_BLOBS) return JPT_BLOB_CACHE_MISSING;
    if (!(f = fopen(path, "rb"))) return JPT_BLOB_CACHE_MISSING;
    if (fseek(f, 0, SEEK_END) || (end = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return JPT_BLOB_CACHE_UNREADABLE;
    }
    size = (size_t)end;
    if (size > JPT_BLOB_CACHE_MAX_BYTES) {
        fclose(f);
        return JPT_BLOB_CACHE_TOO_LARGE;
    }
    table = HEADER_BYTES + (size_t)count * 4u;
    if (size < table + 8u) {
        fclose(f);
        return JPT_BLOB_CACHE_BAD_HEADER;
    }
    if (!(buf = (unsigned char*)malloc(size))) {
        fclose(f);
        return JPT_BLOB_CACHE_NO_MEMORY;
    }
    if (fread(buf, 1, size, f) != size) {
        fclose(f);
        free(buf);
        return JPT_BLOB_CACHE_UNREADABLE;
    }
    fclose(f);
    if (get32(buf) != MAGIC || get32(buf + 4) != VERSION || get32(buf + 8) != count) {
        free(buf);
        return JPT_BLOB_CACHE_BAD_HEADER;
    }
    if (get64(buf + 16) != fingerprint) {
        free(buf);
        return JPT_BLOB_CACHE_OTHER_FINGERPRINT;
    }
    if (get64(buf + size - 8u) != jpt_blob_cache_hash(0, buf, size - 8u)) {
        free(buf);
        return JPT_BLOB_CACHE_DAMAGED;
    }
    pos = table;
    for (unsigned i = 0; i < count; i++) {
        size_t n = get32(buf + HEADER_BYTES + (size_t)i * 4u);
        if (!n || n > size - 8u - pos) {
            free(buf);
            return JPT_BLOB_CACHE_DAMAGED;
        }
        out[i].data = buf + pos;
        out[i].size = n;
        pos += n;
    }
    if (pos != size - 8u) {
        free(buf);
        return JPT_BLOB_CACHE_DAMAGED;
    }
    *storage = buf;
    return JPT_BLOB_CACHE_OK;
}

static void make_parent(const char* path) {
    char dir[1024];
    char* slash;
    snprintf(dir, sizeof dir, "%s", path);
    slash = strrchr(dir, '/');
    {
        char* back = strrchr(dir, '\\');
        if (back && (!slash || back > slash)) slash = back;
    }
    if (slash) {
        *slash = 0;
        if (dir[0]) jpt_fs_mkdir(dir);
    }
}

int jpt_blob_cache_save(const char* path, uint64_t fingerprint, const jpt_blob_t* blobs, unsigned count) {
    size_t size = HEADER_BYTES + (size_t)count * 4u + 8u, pos;
    unsigned char* buf;
    char tmp[1100];
    FILE* f;
    int ok;
    if (!path || !path[0] || !count || count > JPT_BLOB_CACHE_MAX_BLOBS) return 0;
    for (unsigned i = 0; i < count; i++) {
        if (!blobs[i].data || !blobs[i].size || blobs[i].size > 0xFFFFFFFFu) return 0;
        size += blobs[i].size;
    }
    if (size > JPT_BLOB_CACHE_MAX_BYTES || !(buf = (unsigned char*)malloc(size))) return 0;
    put32(buf, MAGIC);
    put32(buf + 4, VERSION);
    put32(buf + 8, count);
    put32(buf + 12, 0);
    put64(buf + 16, fingerprint);
    pos = HEADER_BYTES + (size_t)count * 4u;
    for (unsigned i = 0; i < count; i++) {
        put32(buf + HEADER_BYTES + (size_t)i * 4u, (uint32_t)blobs[i].size);
        memcpy(buf + pos, blobs[i].data, blobs[i].size);
        pos += blobs[i].size;
    }
    put64(buf + pos, jpt_blob_cache_hash(0, buf, pos));
    make_parent(path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "wb"))) {
        free(buf);
        return 0;
    }
    ok = fwrite(buf, 1, size, f) == size;
    ok = fclose(f) == 0 && ok;
    free(buf);
    if (ok) ok = jpt_fs_replace(tmp, path) != 0;
    if (!ok) jpt_fs_remove(tmp);
    return ok;
}
