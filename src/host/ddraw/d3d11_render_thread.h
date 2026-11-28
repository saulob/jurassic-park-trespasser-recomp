/* Threaded Direct3D 11: the guest thread records into a deferred context and a render thread owns the immediate
 * context, executing each command list and presenting. Whatever needs the immediate context on the guest thread
 * (Map for reading, query results, swap chain changes, code that keeps the immediate context) first takes it with
 * d3d11rt_acquire: the recorded commands so far are executed, the render thread goes idle, and the guest records on the
 * immediate context until d3d11rt_resume or the next d3d11rt_present. Without the setting, or when the device cannot
 * record deferred commands, everything stays on the immediate context as before. */
#ifndef JPT_D3D11_RENDER_THREAD_H
#define JPT_D3D11_RENDER_THREAD_H

#include <d3d11.h>
#include <dxgi.h>
#include <stddef.h>
#include <stdint.h>

#include "jpt_render_queue.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    HRESULT hr;
    double present_ms;
    int64_t done_ns;
} d3d11rt_presented_t;

/* needs_driver_lists: no render thread when the runtime would emulate deferred contexts (it replays them serially on
 * the immediate context, so the extra recording only costs time). */
void d3d11rt_configure(int threaded, unsigned max_frames, int needs_driver_lists);
/* Device created or recreated. Returns 1 when commands are recorded for a render thread from now on. */
int d3d11rt_start(ID3D11Device* device, ID3D11DeviceContext* immediate);
/* Executes everything recorded, joins the render thread and releases the deferred context. */
void d3d11rt_stop(void);
int d3d11rt_active(void);
/* Recording is deferred and the render thread is running (not the synchronous fallback). */
int d3d11rt_threaded(void);

/* The context the guest thread records into now. */
ID3D11DeviceContext* d3d11rt_ctx(void);
/* Changes whenever the recording context starts a new command list or changes owner: bindings and NO_OVERWRITE ranges
 * from before are not inherited. */
unsigned d3d11rt_epoch(void);
void d3d11rt_acquire(jpt_rq_barrier_t reason);
void d3d11rt_resume(void);

/* Ends the frame: the recorded commands and Present(sync_interval, flags) are queued (backpressure: the frame queue);
 * without a swap chain only the commands. Returns 0 when not active; the caller presents itself then. */
int d3d11rt_present(IDXGISwapChain* chain, UINT sync_interval, UINT flags);

/* Called on the guest thread for each queued Present, in order, once it has run. */
void d3d11rt_on_presented(void (*fn)(const d3d11rt_presented_t* p));
/* Called on the thread that owns the immediate context right after each frame's Present (GPU timestamp reads). */
void d3d11rt_after_frame(void (*fn)(ID3D11DeviceContext* immediate));

enum { D3D11RT_DATA_GEOMETRY, D3D11RT_DATA_TEXTURE, D3D11RT_DATA_COMPOSITE, D3D11RT_DATA_OTHER };

/* UpdateSubresource on the recording context. Without driver command lists the runtime offsets the source of a
 * deferred update by the box origin a second time; the pointer is compensated here. */
void d3d11rt_update_subresource(ID3D11Resource* resource, UINT subresource, const D3D11_BOX* box, const void* data,
                                UINT row_pitch, UINT depth_pitch, int kind);
/* Data given to the recording (Map writes, updates), counted only while recording is deferred: the texels or bytes
 * the call carries, not what the runtime or driver copies internally. */
void d3d11rt_note_snapshot(size_t bytes, int kind);

void d3d11rt_summary(void);
/* Cumulative guest thread time blocked on the render thread: queue slots and waits for it to go idle. */
double d3d11rt_guest_wait_ms(void);
void d3d11rt_get_stats(jpt_rq_stats_t* out);

#ifdef __cplusplus
}
#endif

#endif
