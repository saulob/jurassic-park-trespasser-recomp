# Trespasser CE and ATX ActionTypes 99–121

This reference covers the extended T-Script actions in the port at `v0.1.5` (`cd7110b6d02a1ac534d48433e3e403825eb0d00c`). They are enabled per custom-level session. The [Custom Levels guide](CUSTOM_LEVELS.md) covers package setup, and the [CE scripting reference](CE_SCRIPTS.md) covers the rest of the script API.

## Evidence and reference builds

| Grade | Evidence |
| --- | --- |
| A | Original source inspected |
| B | Original binary verified by static analysis |
| C | Original binary behavior observed under controlled execution |
| D | Original documentation or shipped example inspected |
| E | An existing regression test exercises the port behavior described |
| F | Manually verified in gameplay |
| G | Behavior or equivalence remains independently unverified |

E identifies assertions in existing tests, including tests with synthetic guest memory and stubbed engine calls. This review inspected those tests without executing them. C covers a previously recovered CE quaternion result for 99. Gameplay verification under F is outside this review. The coverage count is **21 implemented actions with original evidence for their core behavior or interface**, plus **2 reserved IDs with original ATX stub evidence**. The count covers 23 IDs and does not imply every edge case has an original reference.

| Reference | File and version | Architecture | Preferred image base | SHA-256 |
| --- | --- | --- | --- | --- |
| CE | `CD-updatedCE/trespass.exe`, 1.0.135 | x86, PE32 (i386) | `0x00400000` | `e5c270a539c7a39ffd95dd35d75914d7b3fd6d4f6ada214b092a9f3f540670d0` |
| ATX | `atx213/ATYPEX.dll`, 2.13 | x86, PE32 (i386) | `0x01500000` | `c9f84cf4dab3e498dda6761534683ff9ad15b1fb50ce48295056d837c53195c3` |
| Retail | `game/trespass.exe`, 1.0.116 | x86, PE32 (i386) | `0x00400000` | `d88bb548d8f7c893de2d5a2ffb69fa513a3d75b7e5c336990b63ec5cad5679ed` |

Addresses labeled CE, ATX or Retail are preferred-image virtual addresses (VAs). Subtract the listed image base for an RVA. For example, ATX VA `0x0150F512` is RVA `0x0000F512`. Hex field offsets, masks and property IDs are identified separately. The retail addresses refer to build 116.

- **CE documentation.** In `CD-updatedCE/doc`, see `LevelAuthorReadme.txt` under “New: ActionType 99” and “Changed: ActionType 100 - 121 General Notes”, `scripting/ScriptingReadme.txt` under “The loading process” and “ActionType extension interface”, the `ActionType` class in `scripting/API-reference.txt`, and `scripting/samples/{SampleAT,SampleAT2,ATX102}.nut`.
- **ATX documentation and source.** Section numbers below refer to `NEWAT100` through `NEWAT121` in the packaged `ATX_README.htm`. The [TresCom ATX readme](https://www.trescom.org/articles/atx-readme/) reproduces the action reference. Source paths beginning `atNNN…/` are under `ATX_SOURCE/components/features/subsystem/level/actiontypesnew/` in `atx213source.zip` (SHA-256 `76d5b6bdad3cb99416cd80e5cbd9f6b2a0184d7717567e274d253731f738d70f`). The main `atx213.zip` package contains the readme, DLL and `MAPS/RNE/default.ini`. Both archives are listed under ATX 2.13 on the [original download page](https://www.trescom.org/hosted/trespasserhacks/index.html).
- **Retail source.** The behavioral references use [OpenTrespasser commit `081c826b723a5fef2b318009fdaf13a27af908a5`](https://github.com/OpenTrespasser/JurassicParkTrespasser/commit/081c826b723a5fef2b318009fdaf13a27af908a5). File-specific links below pin that revision. Treat it as an engine-source reference and use the identified retail binary for shipped-build claims.
- **Prior investigation.** [References](REFERENCES.md#cheats), [v0.1.5 release notes](RELEASE_NOTES_v0.1.5.md#custom-levels-and-ceatx-compatibility) and the [compatibility commit](https://github.com/saulob/jurassic-park-trespasser-recomp/commit/de02bc58e45aa114e79fee5cb80210b92c976519) record the earlier comparison and implementation. Commit [`d97f00e`](https://github.com/saulob/jurassic-park-trespasser-recomp/commit/d97f00e6ad36f3e058bac7cd1d28b49b73f99515) covers the separate AI activities. The specific binary findings cited here were checked with read-only PE and disassembly inspection. The reference files remain in their original distributions.

## Action overview

Names use the original ATX readme where applicable. Entry points are in [`level_actions.c`](../src/host/level_actions.c) unless otherwise stated. Test names in the sections below refer to [`level_actions_tests.c`](../tests/level_actions_tests.c) unless a different suite is linked.

| ID | Original action name | Port support | CE 1.0.135 | ATX 2.13 | Reference selected by the port | Port entry point | Validation evidence |
| --- | --- | --- | --- | --- | --- | --- | --- |
| [99](#99-scripted-action) | Scripted action | Yes | Native bridge and script class | Undefined | CE | `read_scripted`, `scripted_duration` | B, C (rotation helper), D, E |
| [100](#100-timed-slow-motion) | MatrixTres effect with Timer | Yes | Native, layered speed | Native, absolute speed | CE | `read_action`, `la_speed_slow` | A, B, D, E |
| [101](#101-set-game-speed) | Set new game speed | Yes | Native | Native | CE base multiplier | `read_action`, `la_speed_set` | A, B, D, E |
| [102](#102-set-new-map) | Set New Map | Yes | `ATX102` script fallback | Native | ATX bitmap convention | `read_map`, `level_actions_map` | A, D, E |
| [103](#103-reload-carried-guns) | Reload Anne’s currently active gun(s) | Yes | Native | Native | CE and ATX | `read_reload`, `start_reload` | A, B, D, E |
| [104](#104-modify-player-health) | Modify Anne’s health | Yes | Native | Native | CE and ATX | `start_health` | A, B, D, E |
| [105](#105-play-smk-video) | SMK Video Playback | Yes | Native | Native | CE and ATX, retail player | `read_video`, `play_video` | A, D, E |
| [106](#106-set-hint) | Load New Hint | Yes | Native, localized strings | Native, inline text | CE and ATX | `read_hint`, `level_actions_hint` | A, D, E |
| [107](#107-and-108-reserved-atxdrv-ids) | ATXDRV Mode Start | Reserved | Undefined | Reserved stub | ATX stub | `la_creates` in [policy](../src/host/level_actions_policy.c) | A, D, E |
| [108](#107-and-108-reserved-atxdrv-ids) | ATXDRV Mode Stop | Reserved | Undefined | Reserved stub | ATX stub | `la_creates` in [policy](../src/host/level_actions_policy.c) | A, D, E |
| [109](#109-set-particle-colour) | Set CParticles Colors | Yes | Native | Native | CE and ATX | `start_colour`, `load_action` | A, B, D, E |
| [110](#110-set-object-fixed-speed) | Set Object Fixed Speed | Yes | Native | Native | CE and ATX, retail physics | `read_fixed_speed`, `step_fixed_speeds` | A, B, D, E |
| [111](#111-end-object-fixed-speed) | End Object Fixed Speed | Yes | Native | Native | CE and ATX | `start_action`, `la_fixed_end` | A, D, E |
| [112](#112-set-input-state) | Set Mouse/Keyboard Input State | Yes | Native, movement mask leaves jump | Native, documented move and jump lock | ATX controls | `level_actions_input`, `la_controls_set` | A, B, D, E |
| [113](#113-set-player-ai-type) | Set Player AIType | Yes | Native, signed int | Native, low byte | CE runtime and restore range | `set_player_ai`, `load_action` | A, B, D, E |
| [114](#114-randomized-instance-teleport) | Randomized Instance Teleport | Yes | Native | Native | CE sparse names and documented ATX fallback | `read_teleport`, `start_teleport` | A, B, D, E |
| [115](#115-use-object-and-ammunition) | Use Object (Fire Gun) | Yes | Native | Native | Shared sentinel, retail use | `read_use`, `start_use` | A, B, D, E |
| [116](#116-force-dinosaur-jump) | Force Dino Jump | Yes | Native | Native | ATX impulse via retail physics, CE animal check | `start_jump` | A, B, D, E, G for numerical equivalence |
| [117](#117-initiate-particle-effect) | Initiate Particle Effect | Yes | Native | Native | CE and ATX | `read_particles`, `start_particles` | A, D, E |
| [118](#118-swap-instance-texture) | Swap Instance Texture | Yes | Native, no `LoopCount` | Native, level-wide `LoopCount` | ATX persistence | `start_texture`, `textures_kept` | A, B, D, E |
| [119](#119-set-rain-effect) | Set Rain Effect | Yes | Undefined as a native action | Native, experimental | ATX with documented `Threshold` | `read_rain`, `step_rain` | A, B, D, E |
| [120](#120-set-trigger-fire-count-and-probability) | Set Trigger FireCount and Probability | Yes | Native, accepts fire count zero | Native, retail probability encoding | CE zero count and retail/ATX encoding | `read_trigger`, `start_trigger` | A, B, D, E |
| [121](#121-reload-standalone-guns) | Reload Standalone Gun | Yes | Native | Native | CE list execution and ATX reload convention | `read_guns`, `reload_gun` | A, B, D, E |

## Common behavior and compatibility policy

- Put `int ActionType` and the action properties in a trigger’s numbered `Action00`, `Action01`, … groups or in its own group for a single action. Numbered action groups are read consecutively. Types and defaults below refer to the port unless a reference is named. For native actions the property reader checks the T-Script value type. A missing or mistyped optional property takes its default.
- The custom-level factory pairs actions with marked engine hint-action objects. It reads parameters at setup and normally resolves named objects when firing. An invalid setup or unresolved required object generally causes that action to do nothing. Most effects run immediately, repeat on each eligible trigger fire and have zero trigger sequence duration. The per-action sections describe exceptions and durations of ongoing effects. The enclosing trigger’s own fire count and sequencing still apply.
- Port saves carry session action state in the custom save extension, including tracked repeat counters, base and timed speed, controls, map and hint selection, fixed velocities, eligible AI types, recorded texture swaps, trigger reset counts and rain state. Position, health, ammunition and current trigger fields use the relevant engine object’s save behavior. A new level load or restart starts action state from its level or package defaults, then applies eligible scene or save state. This is separate from importing CE or ATX savegames.
- The reader consumes compatibility bytes in authored CE scenes. Four bytes are consumed for 100, 101, 103, 104, 105, 106 and 113 from scene version 25, and for 102 from version 26. The port interprets the 104/105 run bit and eligible 113 types in those fields. Action 99 has a variable-length record from version 26. Port script state uses its own save data.
- CE provides the script ABI, timed speed layering and the runtime AI-type interpretation. ATX provides map bitmap conventions, rain and the texture persistence flag. For 114 the port follows the documented fallback with validated coordinates. For 119 it reads the documented `Threshold` property. For 112 it uses the documented movement and jump lock, and for 120 it uses the retail encoding and accepts CE’s zero fire count.
- Safety checks cover unresolved or wrong-type objects, asset paths, incomplete placement coordinates, texture indices and nonpositive rain particle counts. Host-side limits include 256 tracked action ordinals for run counters and bounded velocity, texture and reset-count records. ATX plugins, ATXDRV, a general ATX cheat/config bridge and the full CE scripting API are outside this reference’s supported feature set. See the [save, timing and control implementation](../src/host/level_actions_policy.c) and [CE scripting coverage](CE_SCRIPTS.md).

## Action reference

### 99 Scripted action

**Parameters.** Required `string ScriptAT` names a loaded Squirrel class derived from `ActionType`. The class defines any additional properties it needs, including optional `ScriptP00` through `ScriptP19` and nested property groups. The port collects the action’s Groff properties before the guest trigger factory reads the scene and binds them by trigger name and zero-based action-group ordinal. Each action gets its own instance.

| Port callback or binding | Contract |
| --- | --- |
| `constructor()`, `destructor()` | The VM constructs the instance after the world load returns, as the session attaches its scripts. The session invokes a defined destructor during VM teardown. |
| `OnScriptInit(ptrigOwner)` | Runs with the owning trigger. The action’s Groff property context is open during this callback. |
| `BeginPropGroup(symbol)`, `EndPropGroup()` | Enter and leave a property group. Pair the calls even when `BeginPropGroup` returns `false`. |
| `GetPropInt(symbol[, iDefault])`, `GetPropFloat(symbol[, fDefault])`, `GetPropBool(symbol[, bDefault])` | Read the matching type in the active group. A missing or wrong-type property returns the supplied default or `null`. |
| `GetPropString(symbol)` | Returns a string or `null`. The signature has one argument. |
| `GetGroffObjTransform(strObjectName)` | Returns `[v3Pos, r3Rot, fScale]` from the raw Groff object, with Euler rotations composed X, Y, Z. An unknown name returns `null`. Like the getters and group operations, this is scoped to `OnScriptInit`. |
| `OnPostLoad(bSaveGame)` | Called after construction, initialization and restoration of saved script state. The boolean identifies a savegame load. |
| `Run()` | Invoked on trigger fire. Calls queued during world load run after script initialization and before `OnLevelStart` on a fresh load. |
| `ActivateSimStep(bActivate)`, `bIsSimStepActive()`, `OnSimStep(fStepDeltaSeconds)` | Stepping defaults to off. With the flag enabled and the handler present, the action receives positive simulation deltas in seconds. |
| `GetDuration()` | Returns the delay in seconds for the engine’s trigger sequence. The port uses zero for a missing handler, an error or a result other than a positive finite number. |
| `OnPrepareSave()` | Can update `nvram` before the port serializes script state. The port restores `nvram` and stepping for the same `Trigger#ordinal` and class. |
| `OnReset()` | CE documents this callback for its partial reload path. The port recreates action instances on load and restart, so it omits this callback. |

CE documents symbol constants and strings naming those symbols. The port accepts a recognized `ESymbolType` integer, the name of the symbol, or a registered property name. An unrecognized name raises a script error. A missing `ScriptAT`, absent VM, unknown class or class with the wrong base prevents a runnable action. The launcher can classify unsupported or missing script requirements before launch. See [the scripting reference](CE_SCRIPTS.md#action-scripts-actiontype-99) for the wider lifecycle and API coverage.

**Scene and save framing.** CE’s action loader at `0x00612800` leaves the cursor unchanged before scene version 26. From version 26 it consumes a four-byte little-endian flags word. If bit 0 is set, it consumes a four-byte payload length followed by exactly that many bytes, with no padding. Other flags add no bytes. CE’s live script reader at `0x00543E40` uses the same framing. Its writer at `0x00543ED0` sets bit 0 when it has `nvram` to serialize. The payload writer at `0x005421B0` excludes the length word from the count and ends the payload with the word `0xFFFFFFFF` (B).

The port skips the framed CE data, including when the action’s script cannot be instantiated. It checks the flags, length and end marker against the enclosing object section recorded by the scene adapter. An incomplete or malformed record stops the load before the engine reads later fields at a guessed offset. Existing port saves still restore their own `nvram` and simulation-step state.

**Original evidence.** CE’s `LevelAuthorReadme.txt`, `ScriptingReadme.txt` and `API-reference.txt` define the interface (D). `SampleAT.nut` demonstrates `Run`, property lookups and a duration-only action. CE `CScriptedAction` at `0x006127E0` delegates duration to the script and returns zero without it. `GetPropString` at `0x005D0270` checks the single-argument signature and `GetGroffObjTransform` is at `0x0053E470` (B). ATX’s built-in dispatch starts at 100 (`INAT` in `actiontypesnew/codeatinit.inc`, A).

The prior investigation ran only the CE axis-angle and quaternion multiplication routines at `0x0045F4A0` and `0x0041E230` under Unicorn. For Euler angles `(0.3, −0.7, 1.1)` radians, `qZ × (qY × qX)` returned `(0.7650622, 0.2968915, −0.2156724, 0.5291698)` in `(w, x, y, z)` order. This establishes the reference rotation for those inputs (C). The port’s `test_action_scripts` retains the rounded expectation. The full CE callback was outside that execution.

**Port checks.** [`level_actions_world.c`](../src/host/level_actions_world.c), [`jpt_script_session.cpp`](../src/common/jpt_script_session.cpp) and [`jpt_script_api.cpp`](../src/common/jpt_script_api.cpp) implement binding and lifecycle. `test_scripted` covers the trigger factory and duration adapter. `test_scripted_scene` exercises both version-26 record forms, subsequent action fields, malformed data and version-22 cursor behavior. [`custom_level_session_tests.cpp`](../tests/custom_level_session_tests.cpp) checks the object-section sizes produced by scene adaptation. [`script_instance_tests.cpp`](../tests/script_instance_tests.cpp) `test_action_scripts` covers the VM, properties, callback order, timed steps and save restore (E). The port skips CE’s serialized `nvram` contents, and gameplay remains G.

```text
group Action00 = {
    int ActionType = 99
    string ScriptAT = "MyAction"
}
```

Define `class MyAction extends ActionType` with `function Run()` in a loaded level script.

### 100 Timed slow motion

**Parameters.** All optional. `float Speed = 0.3` is a speed multiplier. `int Interval = 4500` is the hold time in milliseconds. `int X = 1200` and `int Y = 1200` are the entry and exit ramp lengths in milliseconds. Nonpositive ramps are instantaneous. A nonpositive `Interval` leaves speed untouched. `bool Frame = false` enables once-only behavior when `true`.

**Timing and persistence.** The effect ramps linearly from the current overlay (normally `1`), holds at `Speed` for `Interval`, then ramps to `1` and releases. A repeat starts from the current overlay. For a new target below `1`, the port shortens entry in proportion to the remaining change when applicable and skips it for a nearly unchanged target. The game speed is `max(0.05, base × overlay)`. Action 101 changes `base` during any phase and the last base remains in effect when 100 ends. Speed inputs below `0.05` are floored and values within `0.001` of `1` snap to `1`.

The phase clock advances from positive game-step deltas using `delta / effective speed × base`. The clock therefore removes the slowdown’s own scaling when it is above the floor, remains scaled by the base and stops when simulation stops. At base `1`, ordinary running can track wall time approximately, but elapsed time spent in a paused menu contributes zero. Port saves restore the active phase, elapsed time, ramps, factors and tracked run count. Fresh loads reset the effect and base.

**Original evidence.** CE `CATXMatrixTresTimedAction` constructor `0x0060DC60` loads float `0.3` from `0x008EAF64`, initializes `Interval` with `0x1194` and copies `0x4B0` into both transition defaults, then reads typed overrides. This is the source of the port’s 1200 ms defaults. CE’s design rationale for that exact value is unverified. Start `0x0060DF60` checks positive hold time and run flags, setup `0x0060DAD0` handles retriggers, and the step at `0x0060D7E0` divides a simulation delta by current speed, multiplies by the base and applies enter/hold/leave. The CE author readme describes layered speed, save behavior and menu interruption (B, D). ATX `_AT100Init` uses the same `0.3` and `4500`, with `X = Y = 0`. `AT100MAIN` and `at100mxttimed/updater/{codeprocs,codert}.inc` use `GetTickCount`, an absolute slow speed, and restore `NormalGameSpeed`. ATX’s timer can elapse in menus and its active 100 effect has no save state (A, D, `NEWAT100`). The CE `BIONICWOMAN` layer described in its readme is outside the port action model.

**Port checks.** `test_speed` covers the speed floor, phase boundaries, retriggering and composition with 101. `test_saves` covers base-speed restoration (E). Timing under a live engine at the speed floor remains G.

### 101 Set game speed

**Parameters and behavior.** Optional `float Speed = 0.4` is the base speed multiplier. The same minimum and near-1 rules as 100 apply. Optional `bool Frame = false` makes it run once when true. The action takes effect immediately, stays until replaced or cleared on load, and composes with an active 100. `Speed = 1.0` returns the base to ordinary speed. Port saves restore the base and tracked run count.

**Original evidence and checks.** CE `CATXMatrixTresSetAction` constructor `0x0060DFF0` loads `0.4` from `0x008E9ED8`. The base setter at CE `0x0060DC00` multiplies by the active timed factor (B). ATX `at101mxtset/{codeatinit,codert}.inc` uses `DefaultSlowSpeed` from `[MatrixTres]` key `BIONICWOMANMXTSlowdownSpeed` and writes `NormalGameSpeed`. `NEWAT101` lists `0.3`, while `components/core/configsettings/constantstrings.inc` sets the shipped 2.13 default to `0.4` (A, D). ATX records the ordinary game speed in its extended save. The port uses a fixed CE default and the layered behavior in 100. `test_speed` covers both actions (E).

### 102 Set new map

**Parameters and behavior.** Required `string Sample` is a BMP name relative to the package’s `MAPS` directory. Optional float `XPos`, `YPos`, `X`, `Y` all default to `0`, with the first pair giving the top-left world anchor and the second pair the bottom-right. Supply finite anchors with distinct X and Y bounds. A trigger fire resolves, validates, decodes and prepares the bitmap for Show Objective before replacing the active map. A failed replacement preserves the image, bounds and save selection. A missing or empty `Sample` leaves the selection alone. A fresh level load clears the selection. The original action has no explicit clearing operation.

ATX uses the bitmap for its `MAP` display. `AT102MAIN` exits on failed file open or read and checks that the BMP header’s file size agrees with the bytes read before releasing the old bitmap. CE’s shipped `ATX102.nut` identifies this number as a script-class fallback. The port draws in the objective view, outside the minimap overlay, and resolves package-relative paths case-insensitively. Its loader checks the BMP signature, declared size, decoded image and usable anchors. Saves keep the active map name and bounds in the existing format. A previously recorded map name that no longer resolves can only be ignored on load.

**Evidence and checks.** `NEWAT102`, `at102loadnewmap/{codeatinit,codert}.inc`, CE `scripting/samples/ATX102.nut` (A, D). `test_map` covers successful replacement, missing and unreadable maps, corrupt bitmaps, empty samples, invalid bounds and preservation across a save/load round trip (E).

### 103 Reload carried guns

**Parameters and behavior.** Optional `int Ammo = -1`, `int AltAmmoCount = 0`, `int LoopCount = -1`, `int Frame = 1`. An `Ammo` of zero or greater sets the exact round count. A negative value selects `MaxAmmo - AltAmmoCount`. Negative offsets raise the result above capacity. The port writes this result directly. `LoopCount` is the number of successful trigger executions, with any negative value unlimited and `0` exhausted. `Frame` is a bit mask, with `1` for the hand, `2` for belt/back slots and `3` for both. The optional consecutive strings `A00`, `A01`, … name eligible guns. Without a list any selected carried gun qualifies. The list scan stops at the first missing or mistyped entry and is capped at 200 names.

Each eligible firing updates the selected `CGun` objects immediately, without animation. A missing player, no matching gun or a zero slot mask leaves the counter alone. A successful fire decrements a positive counter once, even if more than one gun was reloaded. The engine saves the gun ammo and the port saves the tracked counter. Fresh loads use the authored counter. ATX documents the carried hand and secondary gun and has its own save handling. The port checks both retail carried-object slots for the secondary mask.

**Evidence and checks.** `NEWAT103` and `at103reloadgun/{codeatinit,codert}.inc` (A, D). ATX’s helper tests for exactly `-1` before falling back to capacity. CE’s helper at `0x0060E5B0` accepts any negative `Ammo` as the fallback, matching the port (B). `test_reload` exercises slot masks, filtering, repeat limits and saving (E).

### 104 Modify player health

**Parameters and behavior.** Optional `float Frame = 0.0` is the number of hit points to subtract. A negative value adds health. Zero sets health to the player’s maximum. The port writes the result directly, without extra clamping or a voiceover. Optional `bool LoopCount = false` makes it once-only when true. Missing player means no health write. Health is engine state, and the port restores the tracked once-only bit from its save or the bit in a CE v25+ scene.

**Evidence and checks.** `NEWAT104` and `at104playerhealth/{codeatinit,codert}.inc` describe the same operation (A, D). CE `0x0060E7C0` applies the hit-point change and `0x0060E800` reads the version-25 flags (B). `test_health` covers full heal, delta and once-only/scene behavior (E).

### 105 Play SMK video

**Parameters and behavior.** Required `string Sample` is a relative movie name without `.smk`, such as `menu\\briefing` when that asset exists. Optional `bool LoopCount = false` selects once-only playback. The port rejects rooted names, drive prefixes and names containing `..`. It queues one request at trigger time, opens the packaged or game video on the next eligible gameplay frame, pauses while the retail video window plays and resumes afterwards. A later request can replace an outstanding one. A missing file clears the request without playback. The port records the tracked once-only bit, including the CE v25+ scene form. It never saves an in-progress movie.

**Evidence and checks.** `NEWAT105` and `at105playsmkvideo/{codeatinit,codert}.inc` cover the relative-name and playback contract (A, D). ATX describes playback stopping on user input and discourages its use in a start trigger. Port playback and termination are delegated to the retail video window. `test_video` covers queuing, path rejection and playback dispatch with stubs (E). Audio, actual video and user-input termination are G for this review.

### 106 Set hint

**Parameters and behavior.** Optional strings `Sample` and `Frame` default to empty. Supply at least one nonempty part. The port joins two parts with a space, replaces the current hint immediately, and resolves the resulting text as a key in the package hint strings file when available. Without a match it displays the joined text. The stock hint action (28) can replace it. Subsequent 106 fires replace it, the custom save stores it, and a fresh load clears it.

**Evidence and checks.** `NEWAT106` and `at106loadnewhint/{codeatinit,codert}.inc` describe inline hints and ATX save behavior (A, D). ATX documents `Sample` as the lead text and cautions about mixing with 28. CE `LevelAuthorReadme.txt` under “Changed: ActionType 106” and `doc/hint_strings.txt` introduce localization and interoperability with 28 (D). `test_hint` covers joins, localized/fallback strings and stock hint replacement (E).

### 107 and 108 Reserved ATXDRV IDs

The ATX readme names 107 “ATXDRV Mode Start” and 108 “ATXDRV Mode Stop” and reserves both for author testing. The 107 placeholder lists `string Target`. The 108 placeholder has no additional properties. The shipped `_AT107Init` and `_AT108Init` branches in `at107atxdrvstart/codeatinit.inc` and `at108atxdrvstop/codeatinit.inc` return through `NoNewActionType`. Their `codert.inc` bodies are stubs. CE has no corresponding native actions, and the port excludes both IDs in `la_creates`. They create no action instance and have no runtime state. `test_gating` checks the omissions (A, D, E).

### 109 Set particle colour

**Parameters and behavior.** Required `string Sample` names a particle definition. Optional `int R`, `G` and `B` default to `0` for each channel. The port clamps components to `0–255` and writes the packed RGB colour. It applies when the trigger fires or the authored action is read through the scene-load path. A missing definition is skipped. The port retains the original colour for restoration before a world load. It reapplies the authored change at scene load and keeps no independent history of dynamically fired colours in the save extension.

**Evidence and checks.** `NEWAT109` and `at109setdefaultcparticlescolors/{codeatinit,codert}.inc` define the colour assignment (A, D). ATX documents use from `CStartTrigger` because it applies at load. CE writes the colour in Start at `0x0060F080` and invokes Start from Load at `0x0060F110` (B). The port also handles trigger execution through the ordinary action path. `test_colour` checks channel bounds, initial application and undo on load (E).

### 110 Set object fixed speed

**Parameters.** Required `string Sample` names the object to move. Optional floats `X`, `Y`, `Z` default to `0` and give an engine-space velocity in world units per simulation second. Optional `string TeleportDestObjectName` selects another object’s facing at fire time and uses `float Speed = 0.0` as the magnitude instead. `int Interval = -1` gives the duration in milliseconds and any negative value is indefinite. Optional `bool Frame = true` replaces an existing fixed-velocity entry. `false` leaves the existing entry in effect.

**Execution and persistence.** The object must have physics and a named direction source must resolve. The port stores the computed vector and reapplies it with the retail physics velocity path during simulation steps. An interval of zero can still apply velocity on the first advancing step. The effect stops when time expires, the target disappears, or 111 ends it. Velocity remains at its last applied value on termination and ordinary physics continues. The custom save stores the velocity, target and time remaining, with a fresh load starting from no active entries. This is a velocity override and supplies no collision event handling of its own.

**Evidence and checks.** `NEWAT110` and `at110setobjectfixedspeed/{codeatinit,codert}.inc` define the optional orientation source, overwrite flag and interval (A, D). ATX documents saving the active status. The port reuses the retail `CSetPhysicsAction::Start` velocity branch (B, Retail `0x00466900`). `test_fixed_speed` covers orientation sampling, replacement, expiration, save restore and 111 (E). Cross-engine collision outcomes remain G.

### 111 End object fixed speed

**Parameters and behavior.** Required `string Sample` names the object. The action removes the matching fixed-velocity entry immediately and an absent entry is a no-op. The current velocity remains, with further motion handled by physics. It can be repeated and has no independent saved state. A later 110 can start a new entry.

**Evidence and checks.** `NEWAT111` and `at111endobjectfixedspeed/{codeatinit,codert}.inc` (A, D). `test_fixed_speed` checks the paired actions (E).

### 112 Set input state

**Parameters and behavior.** Optional integer `Frame = -1` leaves player command state alone. `0` disables all player commands, `1` enables them, and `2` masks movement and jump. Optional integer `LoopCount = -1` leaves look alone. `0` disables look and `1` enables it. Other values leave the respective setting unchanged. The port applies the mask to the game’s merged command state and hits, zeros movement or look axes as required, and keeps menu handling outside the lock. Repeat fires replace the selected settings. The custom save keeps both settings and a fresh load defaults to enabled.

**Compatibility decision.** ATX classifies mouse clicks with commands and mouse movement separately. `NEWAT112` and `at112setkeysmousestate/{codeatinit,codert}.inc` define the three keyboard states and two mouse states (A, D). CE’s state-2 write at `0x0060F9CE` stores `0xE0FFFFFF`, which clears movement bits while leaving bit 0 (jump). The port clears `0x1F000000` and bit 0 to implement ATX’s movement-and-jump definition (B). `test_controls` checks command state/hit masks, axis handling and save state (E).

### 113 Set player AI type

**Parameters and behavior.** Optional `int Frame = 5`. `0` hides the player’s AI presence and `5` restores the ordinary type. `-1` toggles each current player part independently, mapping `5` to `0` and any other value to `5`. The port writes every other signed integer directly to the parts with AI info. It makes object/AI info private where required and skips absent parts or a missing player. The meaning of arbitrary values outside the engine’s ordinary AI types is unverified.

The action takes effect immediately and can repeat. The port remembers the first available resulting type and restores it from its custom save or a CE scene value only in `0–7`. This range is a load rule. The original per-part values are restored before a world load. A fresh level starts with its own player type unless a scene or trigger sets it. A save carries the resolved type rather than a request to toggle again.

**Original evidence.** `NEWAT113` documents `0`, `5`, default `5` and ATX save support. `_AT113Init` and `AT113MAIN` in `at113setplayeraitypevalue/{codeatinit,codert}.inc` pass the integer into `ChangePlayerPrivAIType` in `ATX_SOURCE/components/features/entity/cplayerpriv/codeprocs.inc`. That function reads and writes a byte. `0xFF` invokes the toggle on two AI records, with the third part sharing one record per the source note. The ATX saver records a type and a flag set when the requested value differs from `5`. Its `core/tresinterfacing/maincallbacks/postlevelload/codert.inc` reapplies the value when the flag says to do so (A, D). CE’s shipped `SampleAT2.nut` presents a script-based example. Its native constructor at `0x0060FA50` sets the default to `5`, Start at `0x0060FB10` compares the full integer against `-1`, and scene Load at `0x0060FBA0` checks version 25 and the saved `0–7` range. Save at `0x0060FC10` writes a type or an unset sentinel (B).

**Port checks.** `test_player_ai` covers the default, explicit values, repeated toggling, signed runtime assignments and the restore range (E). See `la_ai_type` and `la_ai_saved` in [the policy implementation](../src/host/level_actions_policy.c).

### 114 Randomized instance teleport

**Parameters.** Required `group A00` contains `int Frame` (number of location groups) and `int Sample` (number of instance slots), each `1–199`. `string A01` through the numbered `Sample` slot name objects to move. The port allows holes if at least one name is supplied. Sibling `group A01` through the `Frame` slot are alternative layouts. Each takes optional `int LoopCount = 0` as a relative weight and optional `bool R = false` to shuffle the slot-to-destination assignment without replacement. Absent layouts and nonpositive weights are ignored. At least one positive-weight layout is needed. An omitted destination subgroup leaves the slot without a placement.

Each numbered subgroup can contain the following fields.

| Property | Type and default | Meaning |
| --- | --- | --- |
| `TeleportDestObjectName` | String, optional | Resolve the destination at execution and use its position and rotation for the enabled components. |
| `SetPosition`, `SetOrientation` | Boolean, both `true` | Independently control which transform components are assigned. With both false, this subgroup does nothing. |
| `OnTerrain`, `HeightRelative` | Boolean, both `true` | Passed to the retail teleport action as its terrain and height-relative flags. |
| `X`, `Y`, `Z` | Float, world coordinates | All three are required for position when coordinates supply the placement. |
| `XFree`, `YFree`, `ZFree` | Float, degrees | All three are required for orientation when coordinates supply the placement. Rotation is composed in X, Y, Z order. |

**Execution and persistence.** Initialization rejects the whole action if a positive-weight layout contains an enabled subgroup with neither a destination name nor all coordinates required by its flags. Each fire draws one layout and attempts its placements through the retail teleport action at `0x00470A70` (B). Missing moving objects are skipped. A destination name takes precedence when it resolves. If it fails to resolve, complete coordinates supply the transform, and an incomplete fallback skips that placement. The port saves no random draw or shuffle state for 114. The moved objects follow engine scene/save rules and each subsequent fire makes a fresh draw.

**Original evidence and decision.** `NEWAT114` documents fallback both for an omitted destination and a named object that cannot be found (D). ATX `at114randomizedinstanceteleport/{codeatinit,codert}.inc` implements optional subgroups and coordinate validation, but a failed lookup of a named destination takes `AT114MAIN`’s error path. The distributed DLL reaches a null write at ATX `0x015073C6` following the error log (A, B). CE’s constructor at `0x0060FCB0` allows sparse object names. Start at `0x006108C0` takes the omitted-destination coordinate branch at `0x00610C15`, while a failed named-destination lookup branches to the skip path at `0x00610F47` (B). The port combines CE’s sparse main group with ATX’s optional subgroups and implements the documented coordinate fallback so a valid authored placement still works if its destination object is absent. The port’s random sequence is implementation-specific.

**Port checks.** `test_teleport` exercises weighted groups, optional slots, shuffled assignments, coordinate completeness and a missing destination with and without coordinates (E).

```text
group Action00 = {
    int ActionType = 114
    group A00 = {
        int Frame = 1
        int Sample = 1
        string A01 = "MoveTarget"
    }
    group A01 = {
        int LoopCount = 1
        group A01 = {
            bool SetOrientation = false
            bool OnTerrain = false
            bool HeightRelative = false
            float X = 10.0
            float Y = 20.0
            float Z = 3.0
        }
    }
}
```

### 115 Use object and ammunition

**Parameters.** Required `string Target` names the object. Optional `bool Sample`, `LoopCount`, `Interval` and `Frame` all default to `false`. `Sample` temporarily enables the unlimited-ammunition flag during the use call. `LoopCount` requests a manual gun decrement afterwards. `Interval` requests suppression of the first empty click by recording the sentinel when that manual decrement consumes the last round. `Frame` suppresses sending `CMessageUse` after the use call. `LoopCount` and `Interval` are booleans here.

**Execution.** Each fire calls the target’s use method and restores the previous ammunition flag. A missing target is skipped. A non-gun can still respond to use and its message. Manual decrement acts only on guns and examines the count *after* use. Counts above one lose one round. A count of one becomes zero normally, or `-1` with `Interval`. An already empty or negative count becomes `-1`. Combining a manual decrement with a normal gun use can cost two rounds. `Sample = true` with `LoopCount = true` uses the manual count path. The gun’s own cooldown and audio rules still apply. An already-zero gun can enter the empty-click branch before the action’s manual write.

**Why `-1` exists.** ATX defines `CGUN_AMMO_EMPTY_CHECKED_ONCE = -1` in `ATX_SOURCE/components/features/entity/cgun/constants.inc`. `AT115MAIN` in `at115useobject/codert.inc` and the CE use routine at `0x006111D0` both explicitly write it. The CE manual-decrement and empty transitions are at `0x00611246` through `0x0061125D` (A, B). In retail `CGun::bUse`, a positive count can fire, zero takes the first eligible empty attempt, plays the empty-clip sample if configured and then sets `-1`. A later eligible use with negative ammo skips that first-click branch and falls through to ordinary use handling, which can allow swinging the gun. The signed check at Retail `0x0043F3FD` matches that path. Negative ammo represents an empty gun whose empty attempt has been handled. The unlimited-ammo flag controls depletion on firing. See [`CGun::bUse`, especially the zero-count branch](https://github.com/OpenTrespasser/JurassicParkTrespasser/blob/081c826b723a5fef2b318009fdaf13a27af908a5/jp2_pc/Source/Game/DesignDaemon/Gun.cpp#L372-L603).

**Port behavior and persistence.** `start_use` and `la_rounds_left` retain the original sentinel write. CE additionally tries an attached object's use handler before falling back to the instance method (`0x006111F5` through `0x00611216`). The port calls the instance method directly, as ATX does. The engine’s gun save/load stores ammo and cooldown. The temporary flag and the action itself carry no saved state. Ordinary Squirrel `gun.iAmmo = value` goes through the port’s `GunSet`, which accepts nonnegative integers and clamps to gun capacity. The internal transition to `-1` bypasses that binding. Retail T-Script's initial `Ammo` field is a separate constructor property with an upper clamp. [`Gun.cpp` constructor](https://github.com/OpenTrespasser/JurassicParkTrespasser/blob/081c826b723a5fef2b318009fdaf13a27af908a5/jp2_pc/Source/Game/DesignDaemon/Gun.cpp#L113-L135) · [`CGun::pcSave` and `pcLoad`](https://github.com/OpenTrespasser/JurassicParkTrespasser/blob/081c826b723a5fef2b318009fdaf13a27af908a5/jp2_pc/Source/Game/DesignDaemon/Gun.cpp#L762-L786) · [Port Squirrel binding](../src/common/jpt_script_api.cpp).

**Checks.** `NEWAT115` documents the flags (D). `test_use` tests the flag scope, manual decrement, sentinel and message handling (E). The click is verified from engine source. Audible behavior with a given asset, auto-fire sample or sequence of trigger calls remains G.

### 116 Force dinosaur jump

**Parameters and behavior.** Required `string Target` names a dinosaur. Optional `float Push = 0.0` is the scalar impulse magnitude and `float Frame = 0.0` is pitch in degrees. The port resolves and checks the target as an animal and skips missing or unsuitable objects. Each fire is an immediate impulse attempt. A zero magnitude gives no push. There is no jump timer or separate save payload. The resulting motion belongs to the physics engine.

**ATX path.** `_AT116Init` converts the pitch from degrees to radians, and `AT116MAIN` resolves the target and calls `ForceDinoJump`. That helper forms an X-axis pitch quaternion, multiplies the animal’s current orientation by it and builds a synthetic impulse source at `(animal X, animal Y, animal Z − 100)`. It invokes ActionType 10’s `CSetPhysicsAction` with the animal as the target, `Frozen = false`, impulse enabled and `Push` as the scale. Retail takes the source’s location as the impulse origin, rotates local forward `(0, 1, 0)` by the source quaternion and passes `direction × Push`, the origin and sub-object index `0` into the target’s physics handler. The `100.0` literal is verified in ATX and CE. It gives the origin to the physics handler at a point below the animal, while the pitch determines the impulse direction independently. The original references give no design rationale for choosing that origin or distance (G).

**CE and port paths.** CE `CATXForceDinoJumpAction` at `0x00611480` resolves and checks the animal, prepares it for physics, subtracts the double `100.0` at CE `0x0090C160`, composes the pitched direction and calls the physics impulse virtual slot with index `0` (B). The port constructs a retail `CSetPhysicsAction` using the precomputed world-space origin and facing, so it needs no synthetic emitter. `la_pitched` composes the local pitch and `la_forward` normalizes the forward vector. The port does not reproduce the exact CE instruction path, including its distinct physics preparation and quaternion branching. Numerical and physical equivalence for all poses remains G.

**Relationship to AI.** This trigger action does not turn on an AI activity or depend on its settings. ATX’s autonomous `ActJumpNew` can also call `ForceDinoJump` through its own scheduler and `.ini` setup. CE’s separate `ActJump` activity has its own AI selection and jump requests, implemented in the port by [`ai_activities.c`](../src/host/ai_activities.c). Action 116 does not use that activity.

**Evidence and checks.** `NEWAT116`, `at116dinojumpcall/{codeatinit,codert}.inc`, `ATX_SOURCE/components/features/entity/canimal/actjumpnew/{codeprocs,codert}.inc` and `components/standardlibrary/constantdata.inc` establish the ATX call and constant (A, D). The `CSetPhysicsAction::Start` emitter path at Retail `0x00466900` supplies local `(0, 1, 0)` to the quaternion/vector helper at `0x004CD090`, then scales and dispatches the impulse (A, B). `test_jump` verifies the port’s target, origin, directions and impulse arguments in guest memory (E). [`GameActions.cpp`, `CSetPhysicsAction::Start`](https://github.com/OpenTrespasser/JurassicParkTrespasser/blob/081c826b723a5fef2b318009fdaf13a27af908a5/jp2_pc/Source/Lib/Trigger/GameActions.cpp#L385-L432).

### 117 Initiate particle effect

**Parameters and behavior.** Required `string A00` names a `CParticles` effect and `string Sample` the emitter object. Optional `float Frame = 1.0` is the engine’s particle parameter 7, whose full interpretation is unverified. Optional `float Threshold = 0.5` is a scalar supplied to the effect. Use a value inside the particle definition’s threshold range. Each fire samples the emitter’s current position and forward direction and submits a particle effect immediately. An absent emitter or unresolved particle definition skips the action. The port has no action-specific saving or re-emission on reload.

**Evidence and checks.** `NEWAT117` and `at117initparticleeffect/{codeatinit,codert}.inc` document and implement the emitter lookup and two floats (A, D). The port delegates emission to the retail particle engine. `test_particles` covers transform, defaults and missing-object behavior via stubbed calls (E). Visual results remain G.

### 118 Swap instance texture

**Parameters and behavior.** Required `string A00` names an instance with an animating mesh. Optional `int Sample = 1` is the one-based material slot and `int Frame = 0` is the zero-based `AnimXX` texture to copy. Optional `bool LoopCount = false` sets the level-wide persistence policy. The action swaps one material texture immediately and can be fired again. It does not start an animation. Missing instances, non-animating meshes and invalid material or frame indices are skipped. Instances sharing a master mesh can show the same change.

**Persistence.** With no recognized true `LoopCount`, the port retains the original material, reverses its tracked changes before world reload and reapplies compatible recorded swaps when loading a port save. A restart or new level without a save starts with the unmodified material state and runs any applicable triggers. A single action with a target name and `LoopCount = true` switches the entire loaded level to untracked swaps. They have no per-action record in saves, and a fast reload reusing the mesh can retain the change. A full purge or a level transition that rebuilds the mesh starts from the asset again. The flag does not block an independently requested full restart.

**Original evidence and decision.** ATX `_AT118Init` reads `LoopCount` as a boolean and ORs it into `AT118EnableFastLoadNoSave`. `at118swapinstancetexture` records swaps in its reference buffer when tracking, and `features/standalone/fastrestartdisabling/codert.inc` forces a new Groff load for 118 only when that flag is clear. The ATX save/load handlers write and replay the buffer. This is the level-wide policy described in `NEWAT118` (A, D). The CE `CATXSwapInstanceTextureAction` constructor at `0x006119A0` reads `A00`, `Sample` and `Frame`, with no `LoopCount` lookup. Its execution starts at `0x00611B90` and its action-specific load/save slots point to pointer passthroughs at `0x0060B7B0` and `0x0060B7C0` (B). The port uses ATX’s authored flag and its own custom save extension. Exact CE mesh persistence across every restart route remains G.

**Port checks.** `test_texture` covers bounds, swap/undo, save replay and a true flag applying across actions, including same-mesh reload behavior in the fixture (E).

### 119 Set rain effect

**Parameters.** Toggling and choosing an effect are independent. `int Frame = -1` leaves enable state alone, `0` disables and `1` enables. The action stores other integer values as supplied, and the port emitter treats any nonzero current value as enabled. Optional `string Sample` names the `CParticles` effect. Once encoded successfully it replaces the current custom settings using the fields below. Omitting it leaves the effect settings alone. A name that encodes but cannot be resolved produces no drops until the effect can be found or replaced. The readme asks authors to supply all seven settings with `Sample`. The ATX initializer and the port use zero for omitted fields.

| Property | Type and units | Use |
| --- | --- | --- |
| `Radius` | Float, world units | Horizontal radius around the player. |
| `ZFree` | Float, world units | Lower height relative to player Z. |
| `ZTFree` | Float, world units | Upper height relative to player Z. |
| `Interval` | Integer, wall-clock milliseconds | Time between groups. Zero permits a group each eligible update. Use a nonnegative interval. |
| `Number` | Integer, drops per group before grid rounding and filtering | Nonpositive values produce no drops in the port. |
| `Density` | Float, engine parameter 7 | Passed to each particle call. |
| `Threshold` | Float, particle-system threshold | Passed to each particle call. Choose a value in the selected particle definition’s threshold range. |

**Package defaults.** `[RainEffect]` in `ATXconfig.ini` supplies `FeatureEnabled = 0`, `ToggledOn = 0`, `DefaultRadius = 30`, `DefaultMaxCeiling = 15`, `DefaultMinCeiling = 13`, `DefaultDropInterval = 100`, `DefaultDropsPerGroup = 200`, `DefaultThreshold = 0.5`, and `DefaultParam7 = 0.5`. `FeatureEnabled` is required for emission. 119 can change state while emission is disabled. Without a custom `Sample`, `MAPS/RNE/default.ini` supplies the particle style in `[CParticles]`, `[CParticlesMin]` and `[CParticlesMax]`. These groups configure colour, type, priority and per-particle ranges such as size, velocity, spread and lifetime. Angular values in the file are in degrees and converted for the engine. In the shipped file both particle `Number` limits are `1`. That value belongs to the particle definition, while T-Script `Number` sizes the emission grid.

**Timing and save state.** ATX’s pre-render callback uses `GetTickCount`. The port checks wall time during advancing gameplay and emits at most one group per eligible update. It divides the square around the player into `round(sqrt(Number))` cells per side, samples one candidate per cell with random XY and a Z between the two ceilings, rejects candidates outside the radius, and emits accepted particles facing `−Z`. The port uses its own random sequence and caps emitted candidates at 1024 per group. Turning rain off stops new particles. Existing particles belong to the engine and expire normally. Fresh loads start from package settings. Saves restore the toggle and a named custom effect, with no serialized cloud of drops, random sequence or interval timestamp. ATX extension save/load similarly records the enabled flag and custom parameters.

**Threshold correction.** `NEWAT119` specifies float `Threshold`. `_AT119Init` in `at119setraineffect/codeatinit.inc` clears the custom effect, then asks for a float using the `Sample` symbol while filling `ParticleThreshold`. ATX DLL VA `0x0150F512` begins that lookup. At `0x0150F51D` it adds symbol-table offset `0x0F48` (`Sample` in `scriptids/offsets/constants.inc`), and at `0x0150F530` checks for a float. The action’s custom-effect branch requires `Sample` to be a string, so a normally authored custom effect leaves its threshold at zero in ATX 2.13. The port deliberately reads `Threshold` as documented. `DefaultThreshold` is a separate config value for the default rain effect. No native CE rain action was found in the 1.0.135 action class set (A, B, D).

**Evidence and checks.** See `NEWAT119`, the ATX readme’s “Rain Effect” section, `at119setraineffect/{codeatinit,codert}.inc`, `components/features/standalone/raineffect/{codeprocs,codert}.inc`, `components/core/configsettings/{constantdata,constantstrings}.inc`, `components/features/subsystem/savegames/{saving,loading}/codert.inc`, and the shipped `MAPS/RNE/default.ini`. The port reads package settings in [`level_analysis.cpp`](../launcher/level_analysis.cpp). `test_rain` covers gating, distribution, timing, custom threshold and save restore (E). Original rendering and player-facing density remain G.

```text
group Action00 = {
    int ActionType = 119
    int Frame = 1
}
```

With package `FeatureEnabled = 1`, this enables the current rain effect. Use `Frame = 0` in a separate action to stop emission.

### 120 Set trigger fire count and probability

**Parameters and behavior.** Required `string A00` names a trigger and required `int Sample` supplies the current `FireCount`, including zero. Optional `int LoopCount = 100` is probability in percent. Use `0–100`. Optional `bool Frame = false` also updates the stored reset count when true and the target has `FireAtZero`. Reset behavior still depends on the target's trigger configuration. Missing or wrong-type targets are skipped. Each fire updates the current count and probability immediately. The port uses the retail 32-bit probability encoding, `0xFFFFFFFF` at `100`, otherwise `percent × 0x028F5C28` in the 32-bit field. The port does not clamp out-of-range values. The engine saves the current count and probability, and the port save extension records changed reset counts. Fresh loads restore the authored state before any load-time changes.

**Compatibility decision.** ATX’s `_AT120Init` treats a zero-valued `Sample` as missing and a zero `LoopCount` as default probability. CE constructor `0x00611E00` accepts a typed zero, and its Start `0x00612000` writes the raw percentage at `0x00612062`. The port accepts the typed value as CE does, including probability zero, and encodes it the way the retail trigger expects. Retail `0x0046A36F` multiplies by the constant and substitutes all bits set at `100`, matching ATX’s `at120settriggerfirecount/{codeatinit,codert,constants}.inc` (A, B). `NEWAT120` documents replacing both fields, with the reset flag for countdown triggers (D). `test_trigger` covers zero, encoded probability, invalid targets and reset-count save state (E).

### 121 Reload standalone guns

**Parameters and behavior.** At least `string A00` is required. Further consecutive `A01`, `A02`, … name additional guns, capped at 200 entries. The first gap ends the list. Optional `int Ammo = -1` falls back to capacity-relative reload when negative. With that fallback, optional `int AltAmmoCount = 0` is subtracted from `MaxAmmo` and the result is floored at zero. The port computes in a wider integer and caps values above the signed 32-bit limit. A nonnegative explicit `Ammo` is assigned directly, even above gun capacity. The port reloads every listed gun it can resolve, whether carried or free, and skips missing or non-gun objects. It can run on every trigger fire. Ammo remains engine save state, with no action-specific counter or save record.

**Evidence and checks.** `NEWAT121` describes the list and `-1` fallback. ATX `_AT121Init` also reads an undocumented `int Frame` into its list iteration count. `AT121MAIN` treats exactly `-1` as the fallback and can write a negative capacity-relative result (A, D). CE `CATXReloadStandaloneGunAction` at `0x00612360` iterates the authored list. Its helper at `0x00612450` uses any negative `Ammo` for the fallback, computes the result at `0x006124ED` and writes zero for a negative result at `0x0061252E` (B). The port follows CE’s reload rule for 121. The undocumented count override is outside the port interface. `test_reload_guns` covers list iteration, direct assignment, positive, zero and negative capacity-relative results, integer boundaries, and 115’s separate `-1` sentinel (E).

## Verification scope

The original comparisons use source, documentation and focused static binary reads, with prior controlled execution for 99’s rotation helper. Original runtime parity for timing, input, audio, save interchange, cross-level meshes and particle rendering still requires runtime evidence. Existing regression coverage is cited by test name. See [References](REFERENCES.md#cheats) for retained investigation provenance.
