# Performance measurement and the renderer roadmap

This page covers what the port measures about frame pacing and renderer work, how to compare two builds on the same
scene, what Lot 1 of the Graphics & Performance update found and changed, and the smallest changes Lot 2 (render
thread, frame queue, low-latency presentation) needs.

## What is measured

`src/host/frame_metrics.c` is shared by every backend (D3D11, Software, Windows Vulkan, Linux Vulkan). It runs on the
guest thread and makes no device calls.

| Metric | Definition |
|---|---|
| Presented FPS | presented frames divided by the sum of their intervals. A frame is presented when the swap chain's Present succeeds. |
| Rendered FPS | frames that reached a Present call, including ones the swap chain refused (occluded, minimised). |
| Frame time | the interval between two presented frames, from the performance counter. |
| p50, p95, p99, p99.9 | nearest-rank percentiles of the frame time. Bins are 0.1 ms wide; a bin reports the mean of its own samples. Intervals of 200 ms or more are kept exactly. |
| 1% low, 0.1% low | 1000 divided by the mean frame time of the slowest ceil(1%) and ceil(0.1%) of the frames. With fewer than 100 frames, the 1% low is the single slowest frame. |
| Present wait | time the CPU spent inside the Present call: VSync, swap-chain throttling and, on Vulkan, submission and the frame fence. |
| CPU | frame time minus present wait. |
| GPU execution | time the GPU spent executing the frame's command buffers, from timestamps around them; gaps between the frame's submissions are not counted. Vulkan (Windows and Linux) measures it. D3D11 cannot separate execution from waiting in its immediate context, so it shows N/A. |
| GPU elapsed | the GPU timeline from the frame's first timestamp to its last, any time the GPU waited for the CPU in between included. It is never shorter than GPU execution and is not GPU load. D3D11: from the frame's first BeginScene or present pass to just before Present. Vulkan: the frame's first to last timestamp, gaps between its submissions included. |
| Draw calls, batches | guest DrawPrimitive calls; draws submitted to the GPU API. |
| State changes | render, stage and viewport states that changed value. "Redundant sets" set a state to the value it already had (no flush). "Batch breaks" are batches a state change ended; "same GPU state" counts breaks after which the next batch bound exactly the same D3D11 state. |
| Uploads, copies | texture uploads and their bytes (mip chains included), uploads skipped because the GPU already held that content; GPU-to-GPU copies and MSAA resolves. |
| Readbacks | GPU-to-CPU reads, their bytes, the share of those bytes inside the rectangle the CPU access asked for (D3D11 only; "n/a" elsewhere), total time, and the time spent blocked in Map. "Served without readback" counts CPU accesses satisfied from the clear colour, a capture, the front buffer copy or an untouched Lock. |
| Polygons | CPU-rasterised polygons, GPU-drawn ones, and CPU fallbacks of the GPU polygon path. |
| Caches | texture cache (existing or parked texture reused against newly created) and D3D11 state-object cache (blend, depth, rasterizer, sampler) hit rates; Vulkan reports pipeline cache hits against pipelines created. |
| Sections | per-frame terrain, physics (both skeleton steps), AI and CPU polygon time from `perf_sections.c`. |

Where it appears:

- **Normal log, at exit**: two `[perf]` lines for the session and two for gameplay. Gameplay frames are frames in a
  level, after 120 frames there; a frame interval of 1 s or more (loading, Alt+Tab, pause) is a stall: it is left out
  and the 120-frame warm-up starts again.
- **`--perf-log`**: the same two lines for every 5 s window, next to the existing D3D11 `perf-detail` breakdowns.
- **F6**: off, FPS, performance overlay, off. The launcher's "Frame counter" setting still starts in FPS mode; the
  performance mode is for the session only. The overlay shows the last completed second.

GPU timestamps and the Vulkan renderer's CPU timers run only while the F6 performance overlay is shown or `--perf-log`
is given (on Windows Vulkan, also with `JPT_VULKAN_STATS=1`). They switch on and off at the next frame. Results are
read only once the GPU has produced them: from a ring of 4 query sets with `D3D11_ASYNC_GETDATA_DONOTFLUSH` on D3D11,
and after the frame fence the Vulkan renderer already waits on. A frame whose query set is still in flight goes
untimed; nothing waits for a timestamp. When no result exists, the log and the overlay show N/A. The Software renderer
has no GPU timing.

## Comparing two builds

v0.1.4 and earlier do not have the frame metrics above, the F6 performance overlay or the `[perf]` lines. Compare
only measurements both builds produce, in the same way, and never the new lines against nothing.

**Same conditions for every run.** The same PC with nothing else running, the same game version, level and save, the
same camera position (stand still; a moving test must repeat the same walk), the same window size and display mode,
and the same launcher settings: render resolution, MSAA, ambient occlusion, texture filter, water refraction,
enhanced sky, fog, shadows, renderer. Turn VSync off: it caps the frame rate and hides CPU and GPU differences. Use the
same configuration for both builds; a RelWithDebInfo build compiles the lifted code without optimisation and is not
comparable with a Release build.

**Builds.** "Before" is v0.1.4: the published Windows release package, or a Release build of tag `v0.1.4` in a
separate worktree (`git worktree add ..\trespasser-v0.1.4 v0.1.4`, with the `game` folder and `config\local.json`
of this checkout available there). "After" is a Release build of this checkout: `.\tools\build.ps1 -Config Release`.

**Method A: an external frame-time capture (both renderers).** Use a capture tool that records every present of
`trespasser_recomp.exe`, such as CapFrameX or the Intel PresentMon capture application. Both read the presents from
Windows itself, so they measure both builds the same way and need nothing from the game.

1. Start the build, load the save, wait 10 s after the level appears.
2. Capture 60 s with the tool's hotkey.
3. Quit, and repeat steps 1-2 twice more, three captures per build.
4. Compare the tool's average FPS, 1% low and 0.1% low (or P99 and P99.9 frame time) between builds. Use the tool's
   own numbers for both builds: its definition of a 1% low can differ from the port's.

**Method B: the D3D11 `--perf-log` exit lines (D3D11 only).** Both builds write the same `perf-detail` lines at exit with
`--perf-log`, unchanged by Lot 1: `gameplay-stable frames ... average, p50, p95, p99, max, over 20/25/33 ms` and
`Present (includes the VSync wait) ...`.

1. Start each build with `--perf-log`: `.\tools\build.ps1 -Config Release -Run -GameArgs "--perf-log"` in this
   checkout and in the `v0.1.4` worktree.
2. Load the save, keep still for 60 s, quit to the desktop from the menu.
3. In `build\logs\trespasser_recomp_NNN.log`, compare the `gameplay-stable frames` line of both builds. Three runs
   per build.

**Reading the results.** A difference smaller than the spread between runs of the same build is not a result. The new
`[perf] gameplay` lines and the F6 overlay are for comparing builds from Lot 1 onwards, where both sides have them.

## Lot 1: findings and changes

Measured before (logs 217-228, recorded with `--perf-log`):

- About 45 D3D11 draws per frame at about 0.11 ms of submission: batching is not the CPU bottleneck.
- Guest code (physics, scene, culling) was about 15 ms of a 22 ms frame.
- CPU polygons were about 6 ms after the GPU polygon path, and the CPU composite was about 1.2 ms.
- ASSAO Medium was about 4.6 ms of GPU time.
- Readbacks were mostly removed already: deferred page-guarded Locks, store-only callers, regional captures, and
  polygon readbacks limited to their box.

Changes in Lot 1:

- **Frame metrics, overlay and log summary.** Every backend now reports the same pacing and work numbers (above).
- **Readback pack pass limited to the readback box.** `map_target` drew the RGB565 pack over the whole target even
  when only a box was copied out, including for every per-polygon readback (`readback_region`). It now scissors the
  pass to the box. The staging copy and the pixels read are unchanged.
- **Rasterizer state cache.** A biased rasterizer state was keyed by bias step only, so every lookup called `GetDesc`.
  When the depth function changed direction, the state was destroyed and created again. The key now holds the
  direction, which is the only part of `ZFUNC` the bias depends on (`host_tests` checks this).
- **Overlay view reuse.** The DIB present path created a render target view on the back buffer every frame the
  overlay was drawn. It now reuses the presenter's cached view, which a resize already releases.
- **New counters** for redundant state sets, batch breaks to the same GPU state, texture and state-object cache hits,
  upload and copy bytes, and readback bytes against the asked rectangle. These give Lots 2-4 their baseline.

No FPS change is claimed until runs of the comparison procedure above show one.

## Lot 2: the smallest viable architecture

Today everything (guest code, D3D6 translation, D3D11 or Vulkan calls, Present) runs on the guest thread, which owns
the D3D11 immediate context. The boundaries Lot 2 needs:

1. **Command capture at the backend seam.** `jpt_win_backend_ops_t` (`renderer_backend.h`) is already the single entry
   point for every renderer call. Lot 2 inserts one recorder between `d3dr_*` and the backend: the draw arguments, the
   state values the backend would read, and the vertex and index data (copied out of guest memory into a per-frame
   arena) become plain-data commands. Texture contents are passed by generation: a texture's upload is recorded with
   the converted rows, never a guest pointer.
2. **One render thread owning the device.** It replays commands into the existing D3D11 or Vulkan backend, so the
   backends do not change. All D3D11 calls move there: the immediate context is not thread-safe.
3. **Two frames in flight.** The guest records frame N+1 while the render thread replays frame N. Flip enqueues "end
   of frame" and waits only for the slot two frames back.
4. **Synchronous fences for CPU access.** A Lock, GetDC or Blt of a render target, `readback_last_frame`, a device
   loss or a resize flushes the queue and waits for the render thread before `target_sync` decides. This keeps
   today's ordering and semantics exactly; the existing deferred page-guarded Locks keep most of these free.
5. **Resource lifetime.** Release of textures, targets and pools is recorded as a command and done when the frame that
   last used them has passed (deferred destruction per frame slot). Parked textures and pools stay on the render
   thread.
6. **Presentation.** Present moves to the render thread, with a flip-model swap chain, a frame-latency waitable
   object, maximum latency 1 or 2, and the guest waiting on it before it samples input and simulates. That is the
   UnleashedRecomp placement (`WaitOnSwapChain` at the start of the update); on Vulkan, use present IDs and present
   wait as plume does.
7. **Metrics.** `frame_metrics` stays on the guest thread. The render thread hands back its submit time, GPU samples
   and queue depth with each retired frame.

Lot 2 does not need: shader or pipeline workers (D3D11 state objects are created on demand and the cache hit rate is
logged), texture preparation workers, descriptor indexing, GPU geometry processing or frame interpolation. Those belong
to Lots 3, 4 and 8. Lot 8 also needs stable object and camera identifiers from the guest, as Zelda64Recomp's transform
tagging provides; the command recorder is where they would be attached.

## Upstream references

These were read for ideas only; no code was copied.

| Project | Commit read | Licence | What was used as a reference |
|---|---|---|---|
| hedge-dev/UnleashedRecomp | `700bbd2c0d33` | GPL-3.0 | `UnleashedRecomp/gpu/video.cpp`: render queue and thread, dirty-state flush, XXH3 pipeline cache, copy bypass, `WaitOnSwapChain`, GPU timestamp profiler |
| renderbag/plume | `230c502dfe9c` | MIT | swap-chain present wait (DXGI waitable object, Vulkan present ID) |
| rt64/rt64 | `d9817c68ffd7` | MIT | `rt64_workload_queue`, `rt64_buffer_uploader`, `rt64_texture_cache` (hash dedup, deferred deletion), `rt64_framebuffer_renderer` (GPU tile copies instead of readbacks), `rt64_raster_shader_cache` (ubershader while specialised shaders compile) |
| Zelda64Recomp/Zelda64Recomp | `b65c482ed672` | GPL-3.0 | `patches/transform_ids.h`, actor and camera transform tagging, `input_latency.c`, `src/main/rt64_render_context.cpp` |

UnleashedRecomp and Zelda64Recomp are GPL-3.0. Their code must not be copied unless the project adopts GPL-3-compatible
terms.
