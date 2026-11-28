/* Texture preparation (conversion to BGRA, alpha class, generated mipmaps, change hash) started on the resource
 * workers when the game finishes writing a texture, and taken by the renderer when it uploads. A result is used only
 * when the texture's rows, size, format, palette and colour key are still exactly those it was prepared from;
 * otherwise the renderer prepares the texture itself, as without workers. Guest thread only. */
#ifndef JPT_TEXTURE_PREP_H
#define JPT_TEXTURE_PREP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned width, height, levels;
    size_t pitch;
    int format; /* D3DT_FMT_* */
    int keyed;
    uint32_t key_low, key_high;
    uint32_t palette_sum;
    uint32_t palette[256]; /* PAL8 only */
} tp_params_t;

typedef struct {
    const uint32_t* chain; /* every level, level 0 first */
    int alpha_kind;
    uint64_t hash;         /* d3dt_rows_hash of the whole texture */
} tp_result_t;

#define TP_SLOTS 32u
#define TP_BUDGET_BYTES ((size_t)24 << 20)
#define TP_MAX_TEXELS (1024u * 1024u)

/* Uses rw_pool(); without workers every call is a no-op and tp_take finds nothing. */
int tp_active(void);
/* After the game wrote the texture. 1 when a job was started. */
int tp_submit(const void* owner, const tp_params_t* p, const uint8_t* bits);
/* 1 with *out filled when a matching preparation exists (waiting for it, or running it here if no worker took it).
 * The result stays valid until tp_finish(owner). */
int tp_take(const void* owner, const tp_params_t* p, const uint8_t* bits, tp_result_t* out);
void tp_finish(const void* owner);
/* The owner's texture is gone or will be prepared another way. */
void tp_forget(const void* owner);
/* Before the workers stop, a device goes or a level changes. */
void tp_forget_all(void);

typedef struct {
    unsigned in_flight, ready;
    size_t bytes, bytes_peak, free_bytes; /* bytes + free_bytes never exceed TP_BUDGET_BYTES */
    unsigned long long allocations, reuses;
} tp_state_t;
void tp_get_state(tp_state_t* out);

/* The preparation the renderer runs itself: the same as a job does. */
void tp_prepare_now(const tp_params_t* p, const uint8_t* bits, size_t pitch, uint32_t* chain, int* alpha_kind,
                    double* convert_ms, double* mips_ms);

#ifdef __cplusplus
}
#endif

#endif
