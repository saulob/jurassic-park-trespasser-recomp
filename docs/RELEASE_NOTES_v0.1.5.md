# Jurassic Park: Trespasser Recompiled v0.1.5 - Compatibility & Performance Update

**v0.1.5 - Compatibility & Performance Update.** A simpler Graphics page with World Detail, an optional Performance optimizations switch and frame-time tools, texture-based minimaps and better terrain for custom levels, much wider Trespasser CE and ATX compatibility (scripted actions, ending screens, AI jumps and deaths, rain), keyboard control of the game's own menus, and a round of renderer, water, fade and Ambient Occlusion fixes.

**No game files are included.** You need your own legally obtained copy of *Jurassic Park: Trespasser*: a disc image, a copy of the disc, or an existing installation. The launcher reads it, verifies it and installs the game beside the program.

## Introduction

v0.1.5 is an update to [v0.1.4](https://github.com/saulob/jurassic-park-trespasser-recomp/blob/main/docs/RELEASE_NOTES_v0.1.4.md). Everything in the earlier notes still applies and is not repeated here.

Windows (x86) remains the primary platform. The Linux x86_64 AppImage remains experimental, and the Steam Deck has not been validated on physical hardware. The headless tests behind this release are listed under [Testing](#testing); gameplay, real GPU rendering, audio and controllers are checked by hand and are not claimed beyond what is stated here.

## Highlights

- **World Detail** (Standard, High, Maximum) replaces Maximum object detail: how far the world keeps its real 3D models, with finer terrain at High and Maximum.
- **Performance optimizations**: one optional switch (Off by default) for the render thread, shader and pipeline caches, worker threads and Vulkan bindless textures, plus a **Frame rate limit** and an **F6 performance overlay**.
- **Direct3D 11 is the Windows default.** Settings from older versions are migrated once.
- **Texture-based minimaps** for custom levels, and better custom-level terrain and landmarks.
- **Wider Trespasser CE and ATX compatibility**: scripted actions (ActionType 99), ActionTypes 99 to 121 including ATX's particle rain, ending screens (`EndGameDDF`), ActJump and ActDie, level-transition and game-completed callbacks.
- **Keyboard control of the game's menus**, unified with the mouse and the gamepad.
- **Water, fade and occlusion fixes** in Direct3D 11 and Vulkan.
- **Stability fixes** for the Linux mouse, the Active AI crash and the menu and loading crashes reported by players.

## Supported Game Versions and Languages

The four supported game versions are unchanged; the interface, text and subtitle language is a separate choice made in the launcher.

| Release | Version | Windows | Linux |
|---|---|---|---|
| English retail (UK and US) | 1.0.116 | Yes | Yes |
| Russian Fargus | 1.0.116 | Yes | Yes |
| Spanish | 1.1.117 | Yes | Yes |
| Brazilian Portuguese | 1.1.117 | Yes | Yes |

Text, menus and subtitles are available in seven languages (English, Brazilian Portuguese, French, German, Spanish, Russian and Italian) under **Gameplay > Language**, whatever disc version is installed; voices, effects, music and videos stay the English originals. No other retail edition is supported.

## Performance and Rendering

- **Multithreaded rendering and frame pacing.** A render thread with a frame queue and low-latency pacing, asynchronous preparation of resources, and less synchronization between the game and the renderer. These are controlled by the single Performance optimizations switch below.
- **Frame metrics.** The log reports presented FPS, frame-time percentiles (p50, p95, p99, p99.9), 1% and 0.1% lows, present wait, CPU time, GPU time where the API can measure it, draw calls, batches, state changes, uploads, copies and readbacks, for the whole session and for gameplay. `--perf-log` repeats it every 5 seconds. **F6** cycles off, FPS and the performance overlay for the session.
- **Performance optimizations** (Graphics, Off by default, greyed out with the Software renderer): a render thread with a frame queue of one (on Direct3D 11 only when the driver records command lists itself), the persistent Direct3D 11 shader cache and Vulkan pipeline cache in `user_data\cache` (checked against the card, driver, shader set and port version, and rebuilt when they do not match), shader compilation in parallel and Vulkan pipeline prewarming on worker threads, improved texture streaming, and Vulkan bindless textures when the device supports them. It is an option for you to compare, not a promise of a higher frame rate on every machine.
- **Frame rate limit**: Unlimited, 30, 60, 90, 120, 144, 165, 240 or Match monitor. It changes how often frames start, never the game's speed.
- **Vulkan Release builds** are now optimized, and first-frame synchronization of the Vulkan Ambient Occlusion passes was corrected.

## Graphics and World Detail

- **Simpler Graphics page.** The separate Threaded rendering, Frame queue, Low latency, Async resources, Shader cache and Bindless textures settings are gone; Performance optimizations replaces them. A settings file from v0.1.4 is migrated once at the next start: those keys are removed, `max_object_detail = 1` becomes World Detail Maximum, and on Windows `renderer = auto` becomes Direct3D 11. Your other choices are kept.
- **World Detail** ([#1](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/1), Better LOD and draw distance, reported by @GrummelFritz). The three presets push the distance at which objects are drawn and kept as full 3D models well beyond the original game's, and use more detailed mesh levels, which reduces object pop-in. It does not remove pop-in completely, and the level's own far clip stays as it is.

| | Standard | High | Maximum |
|---|---|---|---|
| Objects drawn to (times the level's culling) | 1.2x | 2.0x | 3.0x |
| An object stays 3D until its bounding sphere spans | 256 px | 128 px | 48 px |
| Mesh detail | the game's | finer levels twice as far | always the most detailed |
| Terrain mesh error at 480 lines (near / far) | 4 / 12 | 3 / 9 | 2 / 6 |
| Terrain's own textures out to | 750 m | 1000 m | 1000 m |

  The level's far clip is never extended. When a scene reaches 85% of its polygon or vertex capacity, Maximum drops to High for the rest of that level and the log says why. On Linux only the mesh detail part applies.
- **Fixes at the edge of the picture**: foam on the Cloning Facility's ocean and the opening fade no longer get dark rims or lines from Ambient Occlusion, and transparent materials such as fades, foam, mist and glass are kept out of the occlusion pass where it does not belong.
- **Water refraction**: objects under water stay visible and the refraction artifacts at the water's edge are gone, in Direct3D 11 and Vulkan.
- **Direct3D 11 and Vulkan** stability: render-thread synchronization, Alt+Tab, resource ownership and compiler-warning corrections.
- The experimental effects tried during development (SMAA, AMD CAS, alpha-to-coverage, enhanced lighting and contact shadows) are **not** part of this release.

## Minimap and Navigation

Thanks to Nick3069 and the TresCom community for their feedback on the minimap and on custom-level navigation.

- **Texture-based minimaps.** The minimap reads the level's own terrain colours (GRF, PID and SWP or SPZ files) and composites the visible terrain layers over the base picture, before 3D lighting. The raster is built when the level is ready and cached in `user_data\cache\minimap`; the geometric land colour is used where terrain data is missing.
- **Custom levels.** The terrain textures of custom levels are read the same way, and the geometry bounds used for the map were improved.
- **Landmarks.** Ocean floors, invisible swim limits and collision volumes are no longer drawn as landmarks, and a hollow dock, pier, bridge or platform is drawn as its outline.
- **Objectives and waypoints of custom levels are generated**, not authored: each hint a level sets leads to the triggers that set the next one, the last to its exits, and a level with no hint has its exit as its one objective. Because they come from hints and triggers, they can differ from what the level's author intended, and a level whose world is not the installed game's own may have no map or objective information. Arbitrary objects of a level are not waypoints.
- **Show Objective** and the objective list keep their keys (F4 and F3, D-pad Down and Right).

## Custom Levels and CE/ATX Compatibility

The corrections in this release were found and checked with community levels used during development: **Cloning Facility**, **Stargate: Trespasser Preview v2** and **Castaway CE Standalone**. They are general engine corrections, not level-specific patches, and none of these levels is claimed to be fully played through.

- **Cloning Facility**: a script crash (a register clobbered by script calls inside game functions, see Stability), the transparent opening fade, dark rims on the ocean foam, and the minimap.
- **Stargate: Trespasser Preview v2**: a level that started loading while the game window was inactive no longer stalls, and the loader is activated correctly.
- **Castaway CE Standalone**: used during development of the CE compatibility work.

Thanks to Nick3069 and the TresCom community for feedback on CE scripting, custom ending screens, dinosaur activities and underwater object visibility, and to the original Trespasser CE and ATX developers whose work defines this behaviour.

What follows is **implemented and covered by headless tests**; where it says so, it has **not** been played through in a real level.

- **ActionTypes 99 to 121.** Scripted actions (99, a class derived from `ActionType` named by `ScriptAT`, with `GetDuration`, `GetGroffObjTransform` and property reads), slow motion (100, with Trespasser CE's defaults), player AI type (113), destination coordinates with ATX's fallback (114), ammunition (115), dinosaur jump (116), `LoopCount` persistence (118), rain (119, ATX's particle rain from `[RainEffect]` in `ATXconfig.ini`), fire count (120) and reload (121). Where Trespasser CE and ATX differ the behaviour follows the reference listed in [CUSTOM_LEVELS](CUSTOM_LEVELS.md); the full semantics are in [CE_SCRIPTS](CE_SCRIPTS.md).
- **Scripts.** `FindInstance`, `PhysicsActivate`, `PhysicsDeactivate`, inventory slots, `GetCurrentLevel`, `GetNextLevel`, `SetNextLevel`, `SignalGameCompleted`, `OnLevelTransitionRequested`, `OnGameCompleted` and `OnLevelEnd(false)` are supported. The level's `Player` script is bound to the game's one player object (Cloning Facility's `CPlayerTI`). The host keeps the game's registers and flags across script calls made inside game functions.
- **Endings and AI.** `EndGameDDF` shows the package's own ending screen after the credits or after `SignalGameCompleted`. `EnableAiActivityEx` supports ActJump and ActDie; the other twelve activities are not in the port, and a package that sets their bits is Limited Compatibility.
- **Initialization.** Script instance initialization was improved, and script callbacks are safer.
- **Saves.** Script state and action state are kept in the package's own saves; saves of the game's own format are unchanged.
- **Loading.** A level that starts loading while the game window is not in front no longer stalls, and a custom level's loader is activated correctly. Save, load, restart and level transitions keep script and action state.
- **Textures.** Texhw overrides apply to the textures of the polygons the engine hands to its upload pass. A texture the game draws another way, or rewrites on the CPU, keeps the level's own picture; this is why the Cloning Facility's fade cube still shows its own texels instead of the black override.
- The Custom Levels page, import checks, Play Anyway and the compatibility classifications are as in v0.1.4 and now reflect the features above.

## Controls and Quality of Life

- **Keyboard in the game's menus.** Arrow keys or the Run/Walk and Sidestep keys you bound, Tab and Shift+Tab, Enter, Space, Left/Right on sliders and Up/Down past the last visible row of a list. The keyboard, the mouse and the gamepad share one focus, and the pointer hides while the keyboard or the gamepad moves it. The Controls screen still captures every key while it waits for a binding.
- **Directional navigation, Enter and Space** activate buttons, and sliders and lists respond to the arrows.
- **F6** shows the frame counter and then the performance overlay.
- Menu presentation and loading-screen stability were improved (JPT-PV2EQT).

## Stability and Bug Fixes

Reports from the community led to these corrections. Each is covered by headless tests; none has been independently confirmed on every reporter's machine.

- **Menu freezes and loading crashes** ([#4](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/4), reported by @tristandooreyfb-star, with further reports by @petran79): menu presentation, loading-screen and startup stability were improved (Bug Report JPT-PV2EQT; the comment on #4 writes it JPT-PV2EQTR). The reporter of #4 said it was fixed for them after a later release. Not every reported crash has been reproduced here.
- **Linux mouse** ([#2](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/2), reported by @SergeyLatyshev): the original CD detection problem was fixed in v0.1.2; the mouse problem reported afterwards in the comments is addressed here (Bug Report JPT-QCL2AP).
- **Steam Deck crash** (Bug Report JPT-9YU79C): it has the same Active AI crash signature as JPT-QCL2AP and is addressed by the same correction.

- **Active AI crash** (JPT-QCL2AP): script calls made inside the game's own functions clobbered a register that Enhanced Active AI relied on. The host now preserves registers and flags across them.
- **Input read return value.** The input read keeps its return value across script code.
- **Linux mouse input** (JPT-QCL2AP): relative mouse input no longer freezes after a stale event.
- **Crash diagnostics.** Linux crash reports were reworked to carry the native stack and the loaded modules, and crash reports keep a bounded history of script calls.
- **Vulkan first frame.** The Ambient Occlusion passes are valid from the first frame with occlusion on.
- **Alt+Tab** crash and renderer resources are handled correctly across level transitions.
- **Script callbacks** are safer: registers and flags are preserved around them.
- **Startup diagnostics** are clearer, and the temporary development diagnostics used during this release were removed.
- **Compiler warnings** of the project build were cleaned up.
- Bug Report, crash reports, missing-texture diagnostics and the FPS display are unchanged.

## Windows and Linux

- **Windows**: x86 build with Direct3D 11 (default), Vulkan and the original software renderer. The Windows port is x86; the 64-bit host is groundwork only and is not supported for play.
- **Linux**: native x86_64 AppImage built on Ubuntu 20.04 (glibc 2.31 baseline), experimental. Vulkan is the GPU renderer, Software is the fallback. Real Vulkan GPU rendering on Linux and the Steam Deck were not tested for this release.
- Both executables carry the same three lifted builds: `lift116` (English and Russian Fargus 1.0.116), `lift_es117` (Spanish 1.1.117) and `lift_ptbr117` (Brazilian Portuguese 1.1.117).
- The glibc requirement, the checksums and the test results are under [Testing](#testing) and [Checksums](#checksums).

## Existing Features and Language Requests

- **German** ([#3](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/3), requested by @MordocBP): German text, menus and subtitles are already available under Gameplay > Language. Importing the original German retail disc and German voices are not supported.
- **Nearest (Unfiltered) texture filtering** ([#5](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/5), suggested and tested by @michaelseth) was added in v0.1.4 and remains supported. Thank you.

## Known Limitations

- **No validated high frame rate.** Performance optimizations is off by default and is not a promise of better performance on every machine.
- **Not every CE/ATX behaviour is covered**, and the ATX plugins and other unsupported features still make a level Limited Compatibility. Scripted actions, the instance-script property API and the ending screens are implemented and tested headless; no scripted community level has been confirmed in a full play-through. The other `EnableAiActivityEx` activities, `MaxAiActivateOnRenderDist`, wood sap particles, the stars and meteors sky layers, ATX jumps, projectiles and plugins, and the rest of CE's scripting API are not implemented.
- **Crash after 264 seconds** ([#7](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/7), reported by @frapsxiv) is an open investigation and is not claimed fixed.
- **Texhw overrides on a texture the engine draws another way** (for example the Cloning Facility's fade cube) are not applied; the level's own texture is shown.
- **Custom levels:** Ready is a scanner result, not a play-through; Limited Compatibility levels play without what the port lacks.
- **Custom-level objectives and waypoints** are generated from the level's triggers and hints; arbitrary objects are not waypoints.
- **"HD" means the front end, loading screens and videos**, not a texture pack.
- No dedicated ultrawide HUD, no HDR, no vibration, no mods other than custom levels.
- Linux and Steam Deck testing on physical hardware is still pending.
- Native Windows x64 is not included; the Windows build is x86.
- Windows Vulkan is selectable but Direct3D 11 is recommended. The Windows executable and updater are unsigned.
- Linux is experimental; native True Ultrawide and the Windows HD video pipeline are Windows-only.
- All other limitations in the [v0.1.4 notes](https://github.com/saulob/jurassic-park-trespasser-recomp/blob/main/docs/RELEASE_NOTES_v0.1.4.md#known-limitations) and earlier notes still apply.

## Testing

- **Linux**: 177 passing gate results and 0 failures; 22 runtime capabilities and 31 of 31 lift hooks found; all four supported game versions and all three lifts passed.
- **Full headless gate (Windows and Linux)** on the final sources: 271 passing results, with the Windows build of the runtime and every test target and the Linux build (GCC 13.1.0, Ubuntu 20.04, glibc 2.31) reporting no compiler warnings, and 881,481 checks counted. Three results were not green in that run and were handled separately: `tests\gate_tests.ps1` (the gate's own contract test) hit the gate's 15-minute time limit and passed when run on its own (207 checks, 0 failures, about 9.5 minutes); the feature coverage check named a suite that had not been listed in the feature contract, which was corrected and the check passed again; the Windows/Linux feature parity row failed only as a consequence of those two. The full gate was not repeated after these corrections; only the affected checks were rerun.
- **Final corrections found by the gate**: the host offset manifest and the Linux parity inventory were regenerated, the Linux suites' counts of listed overrides (82) and lift hooks (31) were brought up to date, the frontend test stubs and a source-text assertion in the video subtitle suite were updated, and `presentation_tests` is now run by the Linux gate.
- **Vulkan**: `vulkan_render_tests` passes 3,234 checks on Windows (a real GPU). The same program under Mesa lavapipe (software Vulkan) on Ubuntu 24.04 with the Khronos validation layer on passes 3,234 checks with **0 validation errors and 0 warnings**. The Ubuntu 20.04 baseline machine has no Vulkan driver, so its GPU fixtures were **skipped** there; skipped tests are not counted as passed.
- **Release builds**: the Windows x86 Release (clang-cl, 451 build steps) and the Linux x86_64 Release (GCC 13.1.0, Ubuntu 20.04) built with no warnings. The Linux Release executable passed its own headless gate before packaging (136 passing results, 0 failures); the self-check found all 22 runtime capabilities (including `keyboard_menu`) and 31 of 31 lift hooks. The executable needs at most **glibc 2.30**; the baseline stays 2.31.
- **Release validators**: the final Windows ZIP passed `tools\verify-release.ps1` (contents, no game data, saves, logs, PDBs or `DEBUG_SAULO`), the AppImage passed the project's AppDir and ELF checks, the pinned AppImage runtime check and a headless start in every start mode (`--build-info`, extract-and-run and the FUSE-less file), and both archives were scanned for local development paths in ASCII and UTF-16.
- **Not tested here**: gameplay, real GPU rendering on Linux, audio, controllers, Linux desktops, the Steam Deck and full play-throughs of custom levels need manual testing; headless tests are not a substitute for it. Scripted actions and the other new CE/ATX behaviours are covered by headless suites and reference checks only.

## Credits and Acknowledgements

Thanks to everyone who tested v0.1.4, reported problems and asked for these features:

- @GrummelFritz ([#1](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/1)), @SergeyLatyshev ([#2](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/2)), @MordocBP ([#3](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/3)), @tristandooreyfb-star and @petran79 ([#4](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/4)), @michaelseth ([#5](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/5)) and @frapsxiv ([#7](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/7)).
- Nick3069 and the TresCom community, and the original Trespasser CE and ATX developers.
- Everyone who has made and kept Trespasser levels over the years.

The full credits are in the [v0.1.0 notes](https://github.com/saulob/jurassic-park-trespasser-recomp/blob/main/docs/RELEASE_NOTES_v0.1.0.md#credits-and-acknowledgements).

## Downloads

| Platform | File | Checksum file |
|---|---|---|
| Windows 10 / 11 (x86) | [`JurassicParkTrespasserRecompiled-v0.1.5-windows-x86.zip`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.5/JurassicParkTrespasserRecompiled-v0.1.5-windows-x86.zip) (30,682,802 bytes) | [`JurassicParkTrespasserRecompiled-v0.1.5-windows-x86.zip.sha256`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.5/JurassicParkTrespasserRecompiled-v0.1.5-windows-x86.zip.sha256) |
| Linux x86_64 / Steam Deck (experimental) | [`JurassicParkTrespasserRecompiled-v0.1.5-x86_64.AppImage`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.5/JurassicParkTrespasserRecompiled-v0.1.5-x86_64.AppImage) (50,755,904 bytes) | [`JurassicParkTrespasserRecompiled-v0.1.5-x86_64.AppImage.sha256`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.5/JurassicParkTrespasserRecompiled-v0.1.5-x86_64.AppImage.sha256) |

These links work once the release is published.

Debug symbols, development builds, game data, community levels, saves and logs are not published.

## Checksums

The two `.sha256` files published with the release contain:

```
c4f2e4e56284733602753c0431b9481a119bf534de73035eeee01bb47b9f8b99  JurassicParkTrespasserRecompiled-v0.1.5-windows-x86.zip
0092887a982f482e27e74c49ace793a5b0897d57d68e1d65fe88bef8692bd0aa  JurassicParkTrespasserRecompiled-v0.1.5-x86_64.AppImage
```

Inside the Windows ZIP:

| File | SHA-256 |
|---|---|
| `trespasser_recomp.exe` | `1f5edb1ad57117575ad48c50144d105d65e12a4b3e7180139a6e34cdff643f05` |
| `trg-updater.exe` | `4cccbdeec2482625dd33f15afa93d0302ab75925c464dfbf4d251e3ba3e4fc20` |

## Security

The four final files were submitted to VirusTotal, and the project maintainer provided the reports on 2026-12-02. The links below are the reports for the exact file hashes.

VirusTotal is an additional verification step, not an absolute guarantee of safety. Verify the SHA-256 values before running a file, and download only from this repository's Releases page.

| File | SHA-256 | VirusTotal |
|---|---|---|
| Windows ZIP: `JurassicParkTrespasserRecompiled-v0.1.5-windows-x86.zip` | `c4f2e4e56284733602753c0431b9481a119bf534de73035eeee01bb47b9f8b99` | [VirusTotal](https://www.virustotal.com/gui/file/c4f2e4e56284733602753c0431b9481a119bf534de73035eeee01bb47b9f8b99?nocache=1) |
| Linux AppImage: `JurassicParkTrespasserRecompiled-v0.1.5-x86_64.AppImage` | `0092887a982f482e27e74c49ace793a5b0897d57d68e1d65fe88bef8692bd0aa` | [VirusTotal](https://www.virustotal.com/gui/file/0092887a982f482e27e74c49ace793a5b0897d57d68e1d65fe88bef8692bd0aa?nocache=1) |
| Windows program: `trespasser_recomp.exe` (inside the ZIP) | `1f5edb1ad57117575ad48c50144d105d65e12a4b3e7180139a6e34cdff643f05` | [VirusTotal](https://www.virustotal.com/gui/file/1f5edb1ad57117575ad48c50144d105d65e12a4b3e7180139a6e34cdff643f05?nocache=1) |
| Windows updater: `trg-updater.exe` (inside the ZIP) | `4cccbdeec2482625dd33f15afa93d0302ab75925c464dfbf4d251e3ba3e4fc20` | [VirusTotal](https://www.virustotal.com/gui/file/4cccbdeec2482625dd33f15afa93d0302ab75925c464dfbf4d251e3ba3e4fc20?nocache=1) |

The project does not distribute commercial game files or community levels. You must supply your own legally obtained copy of the game.

## Full Changelog

[v0.1.4...v0.1.5](https://github.com/saulob/jurassic-park-trespasser-recomp/compare/v0.1.4...v0.1.5)
