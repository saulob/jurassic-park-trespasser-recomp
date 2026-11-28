# Performance measurement and the renderer roadmap

This page covers what the port measures about frame pacing and renderer work, how to compare two builds on the same
scene, what Lot 1 of the Graphics & Performance update found and changed, and what Lot 2 (render thread, frame queue,
low-latency presentation, frame rate limit) implements.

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
| CPU | the guest thread's time: frame time minus present wait (with a render thread, minus the wait for a queue slot instead) and minus the pacing wait (Lot 2). |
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

## Lot 2: render thread, frame queue and low latency

Lot 2 is opt-in (Graphics page: Threaded rendering, Frame queue, Low latency mode, Frame rate limit; docs\LAUNCHER.md).
With Threaded rendering Off and the other three at their defaults, the renderers run exactly as in Lot 1.

### What runs where

- **Render queue** (`src/common/jpt_render_queue.c`, both hosts). A ring of 8 fixed-size packets (96 bytes each, copied
  by value, no allocation per packet) and one render thread. The guest thread submits, the render thread executes in
  submission order, and completions come back to the guest thread in order from submit, poll and drain. A frame packet
  waits (condition variable, no spinning) while the Frame queue's number of frames is pending; a drain waits until the
  render thread is idle and is counted by reason. A render thread that cannot start, or a packet that fails fatally,
  leaves a working queue that executes on the guest thread (the synchronous fallback); nothing queued is dropped.
- **Direct3D 11** (`src/host/ddraw/d3d11_render_thread.c`). Every renderer call goes through the recording context: a
  deferred context while threaded, the immediate one otherwise. At Present the deferred context is closed into a command
  list and queued with the Present; the render thread runs `ExecuteCommandList`, `Present` and the timestamp reads. The
  existing batching is unchanged: a command list holds the same ~55 draws a frame the batching already produces, not
  the game's ~4,500 DrawPrimitive calls. Command lists keep their resources referenced, so a texture or target released
  by the game stays alive until the list that uses it has run; `UpdateSubresource` and `Map(DISCARD)` copy their data
  into the list, so a later change never reaches an earlier draw.
- **Vulkan** (`src/vulkan/vk_renderer.c`, `vk_swapchain.c`; Windows and Linux). The guest thread records the frame's
  command buffer as before; the render thread owns `vkQueueSubmit` and `vkQueuePresentKHR`. The swap chain image is
  acquired just before the frame's last pass, once the render thread has presented the frames before it (the swap chain
  and queue are externally synchronised). A frame slot is reused only after its previous submission ran. With two frame
  slots, one frame is queued for the render thread at most.
- **Frame pacing** (`src/host/frame_pacing.c`). At the end of each frame, after Present (or after queuing it) and before
  the game goes on to sample input: the Low latency wait, then the Frame rate limit (a deadline on a high-resolution
  waitable timer; a late frame restarts the schedule instead of bursting). With VSync on, a limit at or above the refresh
  rate adds no second wait.

### What stays synchronous, and why

The guest thread takes the immediate context (Direct3D 11) or the queue (Vulkan) only after the render thread has
executed everything before; the recording resumes at the next scene, batch, clear or present pass.

| Operation | Why |
|---|---|
| Render target and front-buffer readbacks (`Map(READ)`), pixel calibration, CPU-polygon box reads | the CPU needs the GPU's pixels; the pack and copy are recorded first, so the read sees every earlier draw |
| Swap chain resize and recreation, device loss and release | the back buffers and device must be idle |
| HD video frames (`video_hd`) | they draw and present through their own swap chain on the immediate context |
| Vulkan mid-frame flushes, one-shot copies, `vkDeviceWaitIdle` users | the queue is externally synchronised |
| Software renderer | no GPU recording |

Lot 1's readback avoidance (deferred page-guarded Locks, store-only callers, regional captures) is unchanged, so these
waits stay as rare as the readbacks they guard (log 446: 0.001 MB of readback per gameplay frame).

### Low latency mode

Direct3D 11: a flip-model swap chain created with `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`, maximum frame
latency 1, and the wait on its object before the next frame starts; without a waitable swap chain,
`IDXGIDevice1::SetMaximumFrameLatency(1)`. Vulkan: the next frame starts once the GPU has finished the previous one
(its fence). `VK_KHR_present_id` and `VK_KHR_present_wait` are not used: `vkWaitForPresentKHR` needs the swap chain
externally synchronised with the render thread's Present, which would undo the overlap. Low latency keeps the Frame
queue at 1.

### Metrics added

The Lot 1 timing and work lines keep their shape. A third line is logged for a scope (and a ninth line shown in the F6
overlay) only when a render thread or a pacing wait was active:

| Metric | Definition |
|---|---|
| Guest thread | the frame interval minus the wait for a queue slot (threaded) or the present wait (not threaded), minus the pacing wait. This is the "CPU" value of the timing line. |
| Queue slot wait | guest thread blocked by the Frame queue (backpressure) |
| Pacing wait | Low latency wait plus Frame rate limit wait |
| Waits for an idle render thread | drains before readbacks, resizes and the other synchronous operations, with their count |
| Recording closed | `FinishCommandList` (Direct3D 11) on the guest thread |
| Render thread busy / replay / idle | the render thread's whole packet execution, its `ExecuteCommandList` part, its idle time |
| Queue depth | packets pending after each frame's submission, average and high water |
| Packets, packet bytes, snapshot | packets per frame, their bytes, and bytes copied into command lists (uploads, buffer writes) |
| Frames on the render thread / on the guest thread | frames executed asynchronously / by the synchronous fallback |

With a render thread, **present wait** is still the time inside Present, measured on the render thread; frames count
as rendered and presented only when the render thread has called Present, never when queued. At exit the log has a
`[renderer] threaded rendering (Direct3D 11)` or `[vulkan] threaded rendering` line with totals, the waits by reason
and the fallback reason. On Linux the frame interval is still taken where the host presents (`linux_screen.c`); the
render thread's frames and Present times are added from the completions.

### Comparing Lot 1 and Lot 2

Reference: log 446 (Lot 1, Release clang-cl x86, RTX 4070, Direct3D 11, English 1.0.116, Beach, 2560x1440 internal on
a 1920x1080 60 Hz monitor, borderless, VSync On, Nearest, MSAA 1x, AO Off, water refraction and enhanced sky On,
Movement Speed 5x, Jump Height 2x, Invulnerability): 5362 gameplay frames, 53.2 FPS, 18.81 ms average, p50 16.66,
p95 31.74, p99 34.04, p99.9 36.90, 1% low 27.6 FPS, 0.1% low 21.2 FPS, CPU 16.38 ms, present wait 2.43 ms, GPU
elapsed 10.60 ms.

Same build, save, route, settings and cheats for every run; `--perf-log`; three runs per configuration; quit from the
menu so the exit summary is written.

- **A. VSync On, Frame rate limit Unlimited** (reproduces log 446): Threaded rendering Off, then On (Frame queue 1),
  then On (Frame queue 2).
- **B. VSync Off, Frame rate limit Unlimited** (rendering throughput): the same three.
- Optional: Low latency mode On with Threaded rendering On, VSync On.

Compare the `[perf] gameplay` timing line (FPS, average, p95, p99, 1% and 0.1% lows, CPU = guest thread, present
wait), the third `[perf] gameplay` line (queue slot wait, waits for an idle render thread, render thread busy, queue
depth), the exit `threaded rendering` line, and `address space ... in use (peak ...)` for memory. A difference smaller
than the spread between runs of one configuration is not a result. No gain is claimed before these runs exist.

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
