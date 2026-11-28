/* The end of each presented (or queued) frame, before the guest thread goes on to its next one and samples input: the
 * swap chain's latency wait when Low latency mode asks for one, then the Frame rate limit. Both hosts, every renderer;
 * guest thread only. */
#ifndef JPT_FRAME_PACING_H
#define JPT_FRAME_PACING_H

#ifdef __cplusplus
extern "C" {
#endif

void frame_pacing_configure(int fps_limit, int vsync);
void frame_pacing_set_vsync(int vsync);
/* The refresh rate of the monitor showing the game, for Match Monitor (0: unknown). */
void frame_pacing_set_refresh_source(double (*refresh_hz)(void));
/* latency_wait: blocks until the swap chain can take another frame; NULL when there is none. */
void frame_pacing_end_frame(void (*latency_wait)(void));
double frame_pacing_target_fps(void);

#ifdef __cplusplus
}
#endif

#endif
