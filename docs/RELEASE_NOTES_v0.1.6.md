# Jurassic Park: Trespasser Recompiled v0.1.6 - Original Features & Stability Update

**v0.1.6 - Original Features & Stability Update.** The game's own cheat console, level selection and loading screen are back, Trespasser CE mods start from their own main menu, the minimap no longer shows small dark holes, the launcher's updater stops reporting games that are not running, and the program no longer runs the game's original machine code beside the recompiled code when Windows does not enforce DEP.

**No game files are included.** You need your own legally obtained copy of *Jurassic Park: Trespasser*: a disc image, a copy of the disc, or an existing installation. The launcher reads it, verifies it and installs the game beside the program.

## Introduction

v0.1.6 is an update to [v0.1.5](https://github.com/saulob/jurassic-park-trespasser-recomp/blob/main/docs/RELEASE_NOTES_v0.1.5.md). Everything in the earlier notes still applies and is not repeated here.

Windows (x86) remains the primary platform. The Linux x86_64 AppImage remains experimental, and the Steam Deck has not been validated on physical hardware. The headless checks behind this release are listed under [Testing](#testing); gameplay, real GPU rendering, audio, controllers and full play-throughs of custom levels need manual testing.

## Highlights

- **The original cheat console** (Ctrl+F11 in a level) with all 12 retail commands, and **the original level selection** (Ctrl+Shift+Q+W in the main menu). The F10 Cheats menu is unchanged.
- **Trespasser CE mods start the traditional way**: the package's own main menu, `fm.ini` start configuration, and the original New Game and Level Select behaviour.
- **The original loading screen**, rebuilt at the screen's resolution with the retail progress bars.
- **Minimap fix**: small dark holes in texture-based minimaps, such as the ones near the Plantation House in Jungle Road, are gone.
- **Safer start-up** when Windows does not enforce DEP for the program, and no more indefinitely frozen menu presentation ([#8](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/8)).
- **A more accurate updater** that no longer counts terminated or unrelated processes, and a guard against two updates of one installation at the same time.
- **Release hardening**: the game's DLLs load by full path, the development-only geometry diagnostic is inactive in player builds, and Release builds use a production build configuration.

## Supported Game Versions and Languages

The four supported game versions and the seven interface languages are unchanged.

| Release | Version | Windows | Linux |
|---|---|---|---|
| English retail (UK and US) | 1.0.116 | Yes | Yes |
| Russian Fargus | 1.0.116 | Yes | Yes |
| Spanish | 1.1.117 | Yes | Yes |
| Brazilian Portuguese | 1.1.117 | Yes | Yes |

The cheat console and the level selection run the retail code of each version, and the console commands behave the same in all four ([Controls](CONTROLS.md#the-games-own-console-and-level-selection)).

## Original Game Features

These two shortcuts exist in the retail game. The port previously blocked their keys; it now lets them through, and the game runs them as it did in 1998.

- **Cheat console (Ctrl+F11 in a level).** It opens the game's own input line along the bottom left of the screen. Type a command and press Enter; Esc or Ctrl+F11 closes it. F11 alone is still Windowed / Borderless Fullscreen.
- **Level selection (Ctrl+Shift+Q, then W, in the main menu).** Hold Ctrl, Shift and Q and press W to open the game's own Direct Load window, which lists the scene files and loads the one you choose. It is separate from F10's numbered Level Select, which works in a level.
- **All 12 retail console commands**: `INVUL`, `WOO`, `DINOS`, `TNEXT`, `TELE`, `LOC`, `BONES`, `BIONICWOMAN`, `GORE`, `IMOUSE`, `SORT` and `WIN`. The game parses them itself. The port restores the commands the retail builds had compiled out (`INVUL`, and `TELE` in 1.0), gives 1.1's `DINOS` back, and turns away the arguments that crashed the original. The full table is in [Controls](CONTROLS.md#console-commands).
- **`TNEXT`** moves Anne to the level's next teleport point, facing its direction, and starts again after the last one, as in the original. Loading a level or a save starts the list over.
- **Readable at modern resolutions.** On a screen taller than 600 lines the console's font and box are enlarged, kept clear of the screen's edges, and given a half-dark backing so that an empty console can be seen over any scene. The Linux console text is rendered the same way.
- **`LOC`** (Anne's location and facing in the top left corner) is drawn in white with a shadow at a size that follows the resolution, whatever the Windows text state was before.
- **F10 Cheats is unchanged.** The console follows the flags F10 shows (`INVUL`, `WOO`, `DINOS`), and the other way round.

## Custom Levels and CE/ATX Compatibility

- **Traditional Trespasser CE startup.** Play opens the game on the package's own main menu, as when starting a CE mod. Nothing is loaded until you ask, and the launcher and the host never start the scene themselves.
- **Custom main menus.** The package's `menu` folder answers the game's lookups for the whole session (main screen, pictures, buttons and videos); a file it does not have is the game's own. The package's menu is shown as the package drew it.
- **`fm.ini`.** **New Game** loads the `StartLevel` the package's `fm.ini` names, and the Beach (`BE.SCN`) when there is none, as in Trespasser CE. A package without an `fm.ini` starts the level chosen in the launcher. `NewGameMovie=0` turns off the video after New Game, and a package's own opening videos replace the game's.
- **Level selection and Load.** Ctrl+Shift+Q+W lists the scenes of the package first and then the game's own, without repeats. **Load** lists the package's own saves only. **Quit to Main Menu** returns to the package's menu.
- **Save isolation.** Saves and level swap files of a package go to their own folder under `user_data\saves\custom_levels` from the main menu on, for an imported package and a linked one alike. The campaign's saves and those of other packages are never listed.
- **Scripted actions.** Corrections to scripted actions (ActionType 99), instance script properties, and the scene sections passed to the engine.
- **Ammunition.** ActionType 103 (Reload Gun) sets an exact round count from `Ammo`, or the gun's capacity minus `AltAmmoCount` for a negative value, as ATX and Trespasser CE do.
- **Map replacement.** ActionType 102 (Set New Map) loads ATX map bitmaps by their documented convention. A failed replacement keeps the current map, and the selection is saved.
- The reference for all of these is [CE and ATX ActionTypes 99-121](CE_ATX_ACTIONS.md), now covering the evidence for each action.

### Content Author Requests

At the request of their authors, some custom levels are not supported. They are marked Not Supported in the launcher and are not listed by Level Select. See [Content Author Requests](CUSTOM_LEVELS.md#content-author-requests) for the details.

## Loading Screens

- **The original composition in high resolution.** The 640x480 loading picture is shown whole, centred, with the retail progress bar frames and fill, and the captions positioned as the game's own loader lays them out.
- **Readable text.** Captions use the game's own caption font and shadow.
- **Aspect ratio and custom levels.** The picture keeps its proportions with black beside it, and the loads of a custom level's New Game and Level Select use the same screen.

## Minimap

- **Dark holes fixed.** In texture-based minimaps, small enclosed gaps in the level's land outline had masked parts of the terrain, which showed as dark patches. The reported ones near the Plantation House in Jungle Road are fixed.
- **Water stays water.** Only enclosed gaps that do not touch water or the edge of the map are filled, so lakes, rivers and the sea are not painted over.
- **Automatic regeneration.** A minimap cache made by an earlier version is detected as outdated and rebuilt the next time the level loads. Nothing needs to be deleted.

## Stability and Compatibility

- **Guest code interception** ([#8](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/8), reported with logs by @petran79). The recompiled game relies on DEP to catch the game's original machine code and run the recompiled version instead. A log showed a process where DEP did not do this, so the original code ran and skipped the port's corrections, ending in a frozen menu and a crash on New Game. The program now checks at start whether DEP is effective and logs the result. If it is not, it places traps at the entries of the recompiled code so that the same code still runs. If the traps cannot all be placed, the game refuses to start instead of running wrongly. The fix is covered by headless tests; it has not been independently confirmed on the reporter's machine.
- **No indefinite menu freeze.** The Direct3D 11 and Vulkan menu presentation can hold a frame to avoid a blank flash between two menu frames. That hold now gives up once at least 16 presents have been held for 500 ms or more with no menu frame in between, so the picture can no longer stay frozen.
- **Custom-level start.** The start scene of a custom level's New Game is kept in guest memory for the whole run.
- **Linux.** The original Level Select lists a custom session's scenes as on Windows, and the console and `LOC` text are drawn as described above.
- **Regression coverage.** New headless tests cover each of the items above on Windows and Linux.

## Launcher and Updater

- **Running instances are detected accurately.** The launcher recognises a running game by a marker the game process carries for as long as it lives, and counts only live processes that run the same program file. A game or launcher that has exited, or a different program with the same name, no longer blocks the update.
- **Clearer messages.** "Close the game before installing the update." appears only when a game is running; if only another launcher window is open, the message says to close the other launcher window.
- **One update at a time.** The updater holds a lock per installation, so two updates of the same folder cannot interleave. A later update waits up to two minutes and then stops without touching anything.
- **Rollback and player data are unchanged.** The updater still backs up every file it replaces, verifies each new file, restores the old ones if anything fails, and never touches `game`, `user_data` or `logs` (Bug Report JPT-SXHYS4).

### Updating from an earlier version

The old launcher counted processes it should not have, so a v0.1.5 launcher can refuse to update with "Close the game before installing the update." when no game is running. If that happens:

1. Close every Trespasser window, and end any remaining `trespasser_recomp.exe` or `trg-updater.exe` in Task Manager.
2. Try **Restart to update** again.

If it still does not update, install v0.1.6 by hand:

1. Download `JurassicParkTrespasserRecompiled-v0.1.6-windows-x86.zip` and close the launcher and the game.
2. Extract the ZIP. It holds one folder with `trespasser_recomp.exe`, `trg-updater.exe`, `vcruntime140.dll`, `msvcp140.dll`, `assets`, `licenses` and `README.txt`.
3. Copy those files over the same files in your existing installation folder, the one that holds `game`, `user_data` and `logs`, replacing them. The package contains none of those three folders, so your installed game, saves, settings and logs stay as they are.

On Linux, replace the AppImage file with the new one; `game`, `user_data` and `logs` next to it are kept.

## Windows and Linux

- **Windows**: x86 build with Direct3D 11 (default), Vulkan and the original software renderer. Native Windows x64 is not included.
- **Linux**: native x86_64 AppImage built on Ubuntu 20.04 (glibc 2.31 baseline; the binary needs at most glibc 2.30), experimental. Vulkan is the GPU renderer, Software is the fallback.
- Both executables carry the same three lifted builds: `lift116` (English and Russian Fargus 1.0.116), `lift_es117` (Spanish 1.1.117) and `lift_ptbr117` (Brazilian Portuguese 1.1.117).

## Security and Release Quality

- **DLL loading.** The game folder is no longer on the DLL search path. The original DLLs from the disc (`SMACKW32.DLL`, `MSVCIRT.DLL` and `Processor.dll`) are loaded from the installed game's folder by their full path, and their own system dependencies are taken from the Windows system folder only. A game folder without one of them (the official demo has no `MSVCIRT.DLL`) keeps the normal lookup for that DLL.
- **Development diagnostics removed from player builds.** The experimental geometry diagnostic (a world-space geometry bridge with GPU wireframes, used during development) is inactive in a normal build and reads no keys; only the automated tests enable it. It is not a player-facing feature. The temporary development diagnostics used during this release were removed.
- **Production build.** Windows Release builds compile the host and the project's own libraries with ThinLTO and the same optimisation level as before. No performance change is claimed. The PE time stamp is the real link time.
- **Release validation.** The release scripts check the contents of the ZIP and the AppImage, the checksums and the updater, and print the SHA-256 of every file they write.
- **Final verification.** The four final files were checked on VirusTotal by the maintainer; see [Security](#security).

## Known Limitations

- **Not validated in this round: the DLL change and the Direct3D 11 / Vulkan menu hold under real gameplay.** Videos, which use `SMACKW32.DLL`, and menus need manual testing on real machines.
- **The Issue #8 fix** is covered by headless tests and has not been confirmed on the reporter's machine. Why DEP was not effective there is not known.
- **The console and the level selection** run the retail code and have been checked statically and by headless tests; in-game checks are still collected.
- **Custom levels:** Ready is a scanner result, not a play-through. Limited Compatibility levels play without what the port lacks, and some levels are not supported at their authors' request.
- **Crash after 264 seconds** ([#7](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/7)) remains an open investigation and is not claimed fixed.
- Linux and Steam Deck testing on physical hardware is still pending; native Windows x64 is not included; the Windows executable and updater are unsigned.
- All other limitations in the [v0.1.5 notes](https://github.com/saulob/jurassic-park-trespasser-recomp/blob/main/docs/RELEASE_NOTES_v0.1.5.md#known-limitations) and earlier notes still apply.

## Testing

- **Targeted headless checks on the final sources**, Windows: the host, audio and DLL-loading policy suites (537,196 and 2,419 checks), the geometry-bridge suite (367 checks, including that a player build keeps the original `CMesh::Render` override), the build-script checks (180) and the static source rules, all with 0 failures. The Windows Release build had no compiler warnings.
- **Linux** (Ubuntu 20.04, GCC 13.1.0, glibc 2.31 baseline): the AppImage gate passed 134 results with 0 failures, including the ELF, glibc, runtime-capability and lift-hook checks, and the AppImage started headless in every start mode.
- **Release validators**: the final Windows ZIP passed `tools\verify-release.ps1`, and a local ClamAV 1.5.5 scan with current signatures found nothing in the ZIP, its folder or the AppImage.
- **Not rerun for this release**: the complete Windows and Linux gate after the last security changes, the Direct3D 11 and Vulkan renderer suites on real GPUs, and any play-through.
- **Not tested here**: gameplay, audio, controllers, Linux desktops, the Steam Deck and custom-level play-throughs need manual testing; headless tests are not a substitute for it.

## Credits and Acknowledgements

Thanks to everyone who tested v0.1.5, reported problems and sent logs, including @petran79 ([#8](https://github.com/saulob/jurassic-park-trespasser-recomp/issues/8)) and the reporter of the update problem (JPT-SXHYS4), to Nick3069 and the TresCom community, and to the original Trespasser CE and ATX developers whose work defines the behaviour followed here.

The full credits are in the [v0.1.0 notes](https://github.com/saulob/jurassic-park-trespasser-recomp/blob/main/docs/RELEASE_NOTES_v0.1.0.md#credits-and-acknowledgements).

## Downloads

| Platform | File | Checksum file |
|---|---|---|
| Windows 10 / 11 (x86) | [`JurassicParkTrespasserRecompiled-v0.1.6-windows-x86.zip`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.6/JurassicParkTrespasserRecompiled-v0.1.6-windows-x86.zip) (30,709,735 bytes) | [`.zip.sha256`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.6/JurassicParkTrespasserRecompiled-v0.1.6-windows-x86.zip.sha256) |
| Linux x86_64 / Steam Deck (experimental) | [`JurassicParkTrespasserRecompiled-v0.1.6-x86_64.AppImage`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.6/JurassicParkTrespasserRecompiled-v0.1.6-x86_64.AppImage) (50,854,208 bytes) | [`.AppImage.sha256`](https://github.com/saulob/jurassic-park-trespasser-recomp/releases/download/v0.1.6/JurassicParkTrespasserRecompiled-v0.1.6-x86_64.AppImage.sha256) |

These links work once the release is published.

Debug symbols, development builds, game data, community levels, saves and logs are not published.

## Checksums

The two `.sha256` files published with the release contain:

```
7bd0560e35e15d81d35813b4850732953405210cf9eb02d4fc3379a1b5f228d3  JurassicParkTrespasserRecompiled-v0.1.6-windows-x86.zip
24fd35d726787e0b6630ed553b054a81a9d47a431b8b13ef5ff05a9a0d50d6e0  JurassicParkTrespasserRecompiled-v0.1.6-x86_64.AppImage
```

Inside the Windows ZIP:

| File | SHA-256 |
|---|---|
| `trespasser_recomp.exe` | `defada189a0bf426e828db80eb75acb6f92c48d3c02988ed6dcefdbb3392b00b` |
| `trg-updater.exe` | `65c2ad96070e8a7952bf6da4ddb79b7f7c43ccd3a87b6d287e6721c4a5ce2472` |

## Security

The four final files were checked manually on VirusTotal by the project maintainer, who confirmed that all four passed. The links below are the reports for the exact file hashes.

VirusTotal is an additional verification step, not an absolute guarantee of safety. Verify the SHA-256 values before running a file, and download only from this repository's Releases page.

| File | SHA-256 | VirusTotal |
|---|---|---|
| Windows ZIP: `JurassicParkTrespasserRecompiled-v0.1.6-windows-x86.zip` | `7bd0560e35e15d81d35813b4850732953405210cf9eb02d4fc3379a1b5f228d3` | [VirusTotal](https://www.virustotal.com/gui/file/7bd0560e35e15d81d35813b4850732953405210cf9eb02d4fc3379a1b5f228d3) |
| Linux AppImage: `JurassicParkTrespasserRecompiled-v0.1.6-x86_64.AppImage` | `24fd35d726787e0b6630ed553b054a81a9d47a431b8b13ef5ff05a9a0d50d6e0` | [VirusTotal](https://www.virustotal.com/gui/file/24fd35d726787e0b6630ed553b054a81a9d47a431b8b13ef5ff05a9a0d50d6e0) |
| Windows program: `trespasser_recomp.exe` (inside the ZIP) | `defada189a0bf426e828db80eb75acb6f92c48d3c02988ed6dcefdbb3392b00b` | [VirusTotal](https://www.virustotal.com/gui/file/defada189a0bf426e828db80eb75acb6f92c48d3c02988ed6dcefdbb3392b00b) |
| Windows updater: `trg-updater.exe` (inside the ZIP) | `65c2ad96070e8a7952bf6da4ddb79b7f7c43ccd3a87b6d287e6721c4a5ce2472` | [VirusTotal](https://www.virustotal.com/gui/file/65c2ad96070e8a7952bf6da4ddb79b7f7c43ccd3a87b6d287e6721c4a5ce2472) |

Earlier builds prepared for v0.1.6 were never published and are superseded by the files above; the investigation is recorded in [RELEASE_SECURITY](RELEASE_SECURITY.md#v016-antivirus-investigation).

The project does not distribute commercial game files or community levels. You must supply your own legally obtained copy of the game.

## Full Changelog

[v0.1.5...v0.1.6](https://github.com/saulob/jurassic-park-trespasser-recomp/compare/v0.1.5...v0.1.6)
