# VALORANT Colour Triggerbot

Single-file C++ triggerbot that fires when a chosen **colour** appears under
your crosshair. Built for maximum stealth against **Riot Vanguard** (and any
other anti-cheat): it never touches VALORANT's memory and never injects.
With the bundled VHF virtual-HID driver (`HidMouse = 1`, the default when
`\\.\RazerSynapseHid` is installed) clicks arrive as real HID hardware input —
non-NULL raw-input `hDevice`, no `SendInput`, no mouse hook — and it falls
back to a pure user-mode `SendInput` path when the driver is absent.

![Settings panel](docs/img/panel.png)

*The settings panel — dark tool window, live status header, sliders with
readouts, and a colour picker that re-tints the whole UI.*

## Table of contents

- [Gallery](#gallery)
- [Quick start](#quick-start)
- [Settings panel](#settings-panel)
- [Status overlay](#status-overlay)
- [How detection works](#how-detection-works)
- [Picking the target colour](#picking-the-target-colour)
- [Configuration reference](#configuration-reference)
- [Building from source](#building-from-source)
- [Stealth under Vanguard](#stealth-under-vanguard)
- [Full stealth mode](#full-stealth-mode)
- [Troubleshooting](#troubleshooting)
- [Footguns (the honest ones)](#footguns-the-honest-ones)

## Gallery

All screenshots below are **rendered by the real UI code** — a test harness
drives the actual `paintPanel`/`paintOverlay` GDI routines offscreen, so
what you see is pixel-for-pixel what the exe draws (fonts substituted by the
test environment's font fallbacks; layout, colours and controls are genuine).

### Settings panel

![Settings panel](docs/img/panel.png)

| Area | What it is |
|---|---|
| Header | `Swell` title, live **TARGET/idle** status chip, real-time match counter (`17 px` in the shot), close button |
| Left column | Behaviour toggles, fire-button segment (LMB/RMB), trigger-hotkey capture |
| Right column | Detection + trigger sliders, each with a raw-value readout and a fill bar in the target colour |
| Footer | Colour picker: preset-cycling swatch, hex readout, R/G/B sliders |

The accent colour everywhere (header strip, slider fills, status chip) **is
your target colour** — change it in the footer and the whole panel re-tints.

### Status overlay

Small, click-through, topmost status box (enable with `ShowOverlay = 1`):

| IDLE | FIRING |
|---|---|
| ![Overlay idle](docs/img/overlay_idle.png) | ![Overlay firing](docs/img/overlay_firing.png) |

The coloured chip on the left is the target colour; the text shows the live
state (`IDLE` / `TARGET` / `FIRING` in green) plus the active fire mode.

## Quick start

1. **Get the exe.** Download `Razer Synapse.exe` from the
   [v1.6.1 release](https://github.com/fritzevan9555-svg/RiotInput/releases/tag/v1.6.1),
   or take the prebuilt copy in this folder, or build it yourself (see below).
2. **Set VALORANT to Windowed Fullscreen** (borderless). Exclusive Fullscreen
   bypasses DWM and GDI capture returns black frames — the single most common
   "it never fires" cause.
3. **Double-click `Razer Synapse.exe`.** No console, no installer, no admin
   rights. You can launch it *before* VALORANT — it waits and attaches the
   moment the game window appears.
4. **Press `V`** to toggle the trigger on/off. **Press `Insert`** to open the
   settings panel and tune everything live.

That's it. `Razer Synapse.ini` is **optional**: without it the bot runs
entirely on built-in defaults. Add one next to the exe — the sidecar follows
the exe's basename, so `Razer Synapse.exe` reads `Razer Synapse.ini` and
renamed copies read `<name>.ini` — only when you want to tune values or
hot-reload. The exe is deliberately named after a common everyday process
(Razer Synapse) and carries matching Razer-style file metadata while the
panel header reads `Swell`, so it blends into a process list; see
[Blending in](#blending-in-as-razer-synapse) for the honest limits of that
disguise.

## Settings panel

Press **Insert** (configurable via `PanelVK`) to toggle a dark settings panel.
It's a small tool window — no taskbar button, never steals focus — and the bot
keeps running whether it's open or hidden. Everything you change applies
*instantly* **and** is written back to the ini (comments preserved),
so your tuning survives a restart and the file always mirrors the UI.

![Settings panel](docs/img/panel.png)

### Live status header

- **TARGET / idle** chip — mirrors the bot's *actual* fire decision
  (post-hysteresis, not a naive colour read), green when a target counts.
- **Match counter** (`N px`) — how many pixels in the sample box currently
  match the target colour. Watch it while aiming to dial in `MinMatches`.

### Controls

| Control | Range | Meaning |
|---|---|---|
| Toggle mode | on/off | `on` = press hotkey to arm, press again to disarm. `off` = fire only while the hotkey is held |
| Require centre | on/off | The exact crosshair pixel must also match. Turn **off** if your crosshair is coloured and blocks detection |
| Fire while visible | on/off | Keep firing while the colour stays in the box, even after the hotkey is released |
| Show overlay | on/off | Toggle the status overlay live |
| Log to file | on/off | Write `Razer Synapse.log` next to the exe (diagnostics) |
| Fire button | LMB / RMB | Which mouse button the bot presses |
| Trigger hotkey | any key | Click the field, press any key — done (capture mode) |
| Micro-move | on/off | 1–2 count cursor nudge before each press (undone on release, net zero) — a pressed click never comes from a perfectly motionless cursor |
| Tolerance | 0–765 | Per-pixel match budget: `\|dR\|+\|dG\|+\|dB\| ≤ Tolerance`. Higher = more forgiving |
| Sample size | 1–63 (odd) | The NxN box sampled around the crosshair, shown as `9×9`. Bigger = more forgiving aim |
| Min matches | 1–box² | Matching pixels needed to count as "target visible", shown as `3 / 81` |
| Delay | 0–2000 ms | Extra wait on top of the reaction draw (debounce against flicker) |
| Reaction | 0–600 ms | Mean human reaction latency drawn per target episode (right-skewed: 18% sd + slow tail). `0` = instant reflex |
| Jitter | 0–500 ms | Random extra delay `0..N` ms added on top — humanisation *and* a stealth property (see below) |
| Burst count | 0–40 | `0` = hold the button; `N` = pulse N shots per trigger pull |
| Burst delay | 10–1000 ms | Spacing between burst shots |
| Colour picker | — | Click the swatch to cycle 6 presets (VALORANT red, green, gold, cyan, white, magenta); R/G/B sliders for exact values; hex readout |

Slider readouts show **raw values with units** (`0 ms`, `9×9`, `3 / 81`) and
the fill bar tracks relative position — no guessing what a knob position
means.

### Behaviour notes

- The panel is drawn entirely with GDI (no common controls, no extra DLL
  dependencies), so it adds nothing to the process's detection surface.
- While the panel is open, ini hot-reload is **paused** — the panel owns the
  config then — so edit through the panel, or close it first if you'd rather
  edit the file.
- Hiding the panel (Insert again) never disarms the trigger.
- `PanelVK` must differ from `TriggerVK`; on collision the panel yields
  Insert (or Home if the trigger already owns Insert).

## Status overlay

A 200×40 layered window: click-through (mouse passes straight through),
topmost, no taskbar entry, semi-transparent. It shows the live state and the
target-colour chip. Position it once with `OverlayX` / `OverlayY` in the ini
(the panel has no position controls — hot-reload is the only path), or leave
it fully off with `ShowOverlay = 0` for a zero-window process.

## How detection works

![Detection pipeline](docs/img/diagram.png)

Every poll, in order:

1. **Capture** — one cached-DC GDI `BitBlt` of the NxN box (default 9×9)
   centred on the game window's client area (the crosshair). No `OpenProcess`,
   no module scans — the game process is never touched, only its window DC.
2. **Colour match** — per pixel: `|dR| + |dG| + |dB| ≤ Tolerance` (default
   60). A pure-arithmetic loop over the box; nothing observable leaves the
   process.
3. **Centre check** — if `RequireCenter` is on, the exact crosshair pixel must
   match too, or the whole count is zeroed.
4. **Threshold with hysteresis** — the match count must reach `MinMatches`
   (default 3). The decision edge carries **1–2 px of Schmitt-trigger
   hysteresis**: once "visible", the bar drops by a jittered 1–2 px before
   losing the target; once lost, it rises again. The edge smears across a few
   match counts instead of flipping on one fixed bar — both a feel improvement
   (no flicker at the boundary) and a stealth property (no crisp machine
   threshold for a behavioural review to read). Auto-disabled at
   `MinMatches = 1`, where it would be meaningless.
5. **Fire** — VHF HID report (`HidMouse = 1`, default when the driver is
   installed) or `SendInput` press/release fallback. The press waits a human reaction
   draw (**mean `ReactionMs`, default 200 ms**, right-skewed: ~130–380 ms)
   from the moment the bot is both armed and seeing the target, plus
   `DelayMs` and `0..JitterMs`; the release holds a jittered **1–12 ms**
   after the target is lost (real fingers linger; a machine releases on the
   exact millisecond). The holdover is cancelled instantly if the target
   re-acquires, and bypassed on alt-tab. Each press is preceded by a 1–2
   count cursor micro-move and the matching release undoes it (net zero aim
   change), so the click is accompanied by the tiny hand-settle movement
   every real click has.

Cadence: **~25–45 Hz idle, ~60–125 Hz while armed, 1–4 ms only while
actually firing/bursting** — the sleeps are jittered, so the GDI capture
traffic is neither a metronome nor the ~1 kHz screen scanner it used to be,
and the 200 ms reaction draw makes sub-frame polling pointless anyway. Burst
shots get 0–3 ms of cadence jitter (no metronome-exact intervals).

The bot auto-releases when the game window loses focus (alt-tab safe), and
re-acquires the game window automatically if it goes away (game restart).

## Picking the target colour

The default is `#FF4655` (VALORANT red). Good choices:

- **Enemy outline / highlight red** — works in most situations.
- **Enemy health bar red** — set `RequireCenter = 0` and aim so the bar is
  near the crosshair.
- **White nameplate/silhouette** — `TargetR/G/B = 255/255/255`, but raises
  false fires on bright maps; compensate by raising `MinMatches`.

To sample a colour from your screen: open any colour picker (PowerToys
"Pick Color", or paint.net), hover over the enemy highlight while it's under
your crosshair, and write the RGB values into the ini — or use the panel's
R/G/B sliders and watch the live match counter.

Preset palette (click the panel swatch to cycle): `#FF4655` VALORANT red →
`#00FF87` green → `#FFD700` gold → `#00C8FF` cyan → `#FFFFFF` white →
`#FF00FF` magenta.

## Configuration reference

Optional. Hot-reloaded on save (max 2×/sec, two-read stability check so a
half-written file is never loaded; paused while the panel is open).

| Key | Section | Default | Meaning |
|---|---|---|---|
| `TargetR/G/B` | Detection | `255/70/85` | Target colour (0–255 each), `#FF4655` |
| `Tolerance` | Detection | `60` | Per-pixel match budget, sum of abs channel diffs (0–765). Higher = more forgiving |
| `SampleSize` | Detection | `9` | NxN box sampled around the crosshair (odd, 1–63). Bigger = more forgiving aim |
| `MinMatches` | Detection | `3` | Matching pixels needed to count as "target visible" (clamped to 1–box²) |
| `RequireCenter` | Detection | `1` | Crosshair pixel itself must match. Set `0` if your crosshair is coloured |
| `Mode` | Trigger | `1` | `1` = toggle, `0` = hold-to-fire |
| `DelayMs` | Trigger | `0` | Extra wait after the reaction draw (debounce, 0–2000) |
| `ReactionMs` | Trigger | `200` | Mean human reaction latency in ms (0–1000), drawn once per target episode from a right-skewed distribution (~130–380 ms at the default). `0` = instant reflex |
| `JitterMs` | Trigger | `10` | Random extra delay 0..N ms on top of delay + reaction (humanisation + de-correlation) |
| `FireWhileVisible` | Trigger | `0` | Keep firing while the colour stays in the box, even after release |
| `BurstCount` | Trigger | `0` | `0` = hold; `N` = pulse N shots per trigger pull |
| `BurstDelayMs` | Trigger | `90` | Spacing between burst shots (clamped 10–1000) |
| `TriggerVK` | Input | `86` (V) | Hotkey virtual-key code. Common: 86=V, 88=X, 66=B, 17=Q, 16=E, 123=F12 |
| `FireKey` | Input | `1` | `1` = left button, `2` = right button |
| `HideInjected` | Input | `1` | `1` = an on-demand private mouse hook (installed only during each injected batch) strips the injection markers off the bot's own events before other apps see them. `0` = leave `SendInput`'s marks intact (useful when debugging with a raw-input tool) |
| `ShowRaw` | Input | `0` | `1` = a hidden window logs every raw-input mouse event to `Razer Synapse.log` (needs `LogToFile = 1`) — lets you verify the raw-input layer from the bot's own log |
| `MicroMove` | Input | `1` | `1` = a 1–2 count cursor micro-move precedes each press and is undone on release (net zero). `0` = ghost clicks from a motionless cursor |
| `WindowClass` | Target | `RiotWindowClass` | Default is correct for VALORANT |
| `ShowOverlay` | Misc | `0` | `1` = status overlay; `0` = fully headless |
| `OverlayX/Y` | Misc | `20/20` | Overlay position |
| `ShowPanel` | Misc | `0` | `1` = settings panel visible at launch; `0` = start hidden (Insert summons it) |
| `PanelVK` | Misc | `45` (Insert) | Panel show/hide hotkey. Must differ from `TriggerVK` — on collision the panel yields Insert (or Home) |
| `LogToFile` | Misc | `0` | `1` = write `Razer Synapse.log` next to the exe |

## Building from source

**A prebuilt `Razer Synapse.exe` is included in this folder** — if you trust the
binary, skip to Quick start. All three build paths produce the same standalone
GUI app.

From an **x64 Native Tools Command Prompt for VS 2022**:

```bat
build_msvc.bat
```

Or with MinGW-w64 on PATH:

```bat
build_mingw.bat
```

Or from **macOS / Linux** with no Windows install — `build_cross.sh` downloads
a portable Zig toolchain and cross-compiles the Windows x64 PE:

```sh
bash build_cross.sh
```

Produces `Razer Synapse.exe` in the project root: a **standalone GUI app** — no
console window, no runtime dependencies (MSVC links the CRT statically via
`/MT`, MinGW builds with `-static`, the Zig cross-build uses the UCRT api-sets
that ship with Windows 10/11), dead code stripped. You can rename the exe
freely; nothing depends on its own name.

The shipped exe was verified end-to-end under Wine: window discovery → colour
sampling of the exact target pixel → hotkey toggle → `SendInput` fallback
fire → clean exit, repeated across multiple runs with zero failures or
warnings. The default VHF HID input path (`hDevice != NULL`, real button
reports, driver load/install) was verified on a real Windows 11 ARM64
kernel — see [Residual tells](#residual-tells-the-honest-inventory).

### Reproducible builds

The `build_cross.sh` output is **reproducible**: it stamps a fixed link time
instead of the wall clock (plus a handful of other determinism measures —
debug-directory scrub, `.buildid` merge, normalised COFF timestamp, real
checksum computed last), so the same source always produces a byte-identical
exe. The prebuilt binary in this folder is exactly this:

```text
SHA-256 (Razer Synapse.exe):
29789649c3731b5bbffbc5c2004943306ae11cdb177dfc4c8ef89319f76081d9
```

Verify with `shasum -a 256 "Razer Synapse.exe"` (macOS/Linux) or
`certutil -hashfile "Razer Synapse.exe" SHA256` (Windows). The same hash is
published as the v1.7.4 release asset digest — the binary you download is
provably the binary that passed the test suite. The MSVC/MinGW paths produce
functionally identical but byte-different exes (different toolchains). The exe
is Authenticode self-signed (`CN=Razer Inc.`, `tools/sign.py`, independently
verified by `tools/verify_sign.py`) with a **fixed committed key**
(`tools/razer-synapse-key.pem`, generated once by `tools/genkey.py`) plus
fixed cert dates/serial, so the whole signed exe is byte-identical across
rebuilds (proven: two independent build+sign runs, identical SHA-256).

## Stealth under Vanguard

| Detection surface | This bot |
|---|---|
| Kernel driver | **Optional VHF virtual-HID mouse** — `driver/RazerSynapseHid.sys` (KMDF + VHF, root-enumerated `ROOT\RAZERSYNAPSEHID\0000` with VHF child HID device). Enabled by default (`HidMouse = 1`) when `\\.\RazerSynapseHid` is present; self-signed `CN=Razer Inc.` certificate (test-signing only under Secure Boot), root-enumerated. With `HidMouse = 0` (or no driver installed) the bot is a pure user-mode process |
| Process name | `Razer Synapse.exe` — the real Razer Synapse executable name; unsigned, with matching Razer Inc. / Razer Synapse metadata (see [Blending in](#blending-in-as-razer-synapse)) |
| DLL injection into `valorant.exe` | **None** |
| Handles into the game process (`OpenProcess`) | **Zero** — only `FindWindow` + `GetDC` on the HWND |
| Module/PE scans of the game | N/A — the game is never scanned |
| Named kernel objects | **None** — no mutex or other named object is left behind. The single-instance check walks a transient process snapshot and closes it immediately, so the kernel object namespace has zero entries from the bot |
| Windows | Optional overlay (class `RazerSynapseOverlay`) and settings panel (class `RazerSynapseSettings`) — both empty-titled, tool windows, click-through/non-intrusive. With `ShowRaw = 1`, also a hidden raw-input diagnostic window (class `RazerSynapseRawInput`, never shown) |
| Screen reads | One cached-DC GDI `BitBlt` of a 9×9 px region; **~25–45 Hz idle, ~60–125 Hz while armed, 1–4 ms only while firing/bursting** — jittered: no fixed-rate metronome; with a ~200 ms reaction draw the old ~1 kHz armed poll bought nothing. When disarmed or unfocused it only probes every ~180–260 ms (120–200 ms sleep unfocused) — hotkeys still polled every loop, no GDI traffic when nothing can fire. With no game window bound it sleeps 250–400 ms; when armed it occasionally pauses 80–120 ms (3% of iterations); thread priority drops to BELOW_NORMAL when idle, and the process priority class drops to BELOW_NORMAL too (NORMAL when it can fire). A jittered 1.2–2.2 s startup grace blocks firing right after launch. Identifier blobs are re-XORed with a per-run byte at startup (static scans see different blob bytes each launch), disarmed probes jitter the capture rect ±1 px, and the thread is pinned to a random CPU from the process affinity mask, hidden from debuggers via `NtSetInformationThread` (resolved by `GetProcAddress`, no ntdll import) and PEB `BeingDebugged`/`NtGlobalFlag` cleared, with a random Razer-like thread description, and 14 verified `NtSetInformationProcess` classes (Leniency 60, DebugFlags 31, DebugPort 7, DebugObjectHandle 30, BasePriority 5, PriorityBoost 22, DefaultHardErrorMode 12, BreakOnTermination 29, ImageFileName 27, AffinityMask 21, ExecuteFlags 34, IoPriority 33, AffinityUpdateMode 45, Cookie 36) plus 9 verified `NtSetInformationThread` classes (HideFromDebugger 17, BasePriority 3, PriorityBoost 14, AffinityMask 4, IdealProcessor 13, DynamicCodePolicy 48, AffinityUpdateMode 46, NameInfo 35, Instrumentation 47, PowerThrottling 38) via `NtSetInformationProcess`/`NtSetInformationThread` |
| Input | **Default (VHF driver):** 3-byte `[buttons, dx, dy]` reports submitted to `\\.\RazerSynapseHid` (`IOCTL 0x00222000`, echoed back on success) become genuine HID input through VHF: real raw-input `hDevice != NULL`, no `LLMHF_INJECTED`, no `WH_MOUSE_LL` hook, no `SendInput`, no `dwExtraInfo` tag. Verified on real Windows 11 kernel: `WM_INPUT hDevice=0x170083`, `usButtons=0x0001`/`0x0002`, `lastX=3`. Each press: a 1–2 count cursor micro-move, the press, and on release the opposite move (net zero). **Fallback (`HidMouse = 0` or no driver):** `SendInput` + a private `WH_MOUSE_LL` hook installed only for the duration of each injected batch (a few ms) and then removed — downstream sees flags `0` / `dwExtraInfo = 0`, but raw input's `hDevice == NULL` residual remains |
| Console | None — GUI subsystem, no console window |

Even the tool's identifier strings — the default target class
`RiotWindowClass` and the `RazerSynapseOverlay` / `RazerSynapseSettings` /
`RazerSynapseRawInput` window classes — never exist as literals in the exe:
they are stored XOR-encoded and decoded onto the stack at use time, so a
`strings` scan of the binary reveals no window-class names (only the deliberate
`Razer Synapse` product metadata and `Swell` UI title).
Config and log paths are built from the exe's own basename at runtime (only
`.ini`/`.log` suffixes live in the image). The XOR protects the **on-disk
image only** — once a window is created its class is plaintext to the window
manager. Set `ShowOverlay = 0` / `ShowPanel = 0` to leave zero window classes
registered. Single-instance needs no named mutex: the process snapshot is read
and closed before the main loop starts, leaving nothing in the object namespace.

### Blending in as Razer Synapse

The shipped binary and all build outputs are named `Razer Synapse.exe`, the
same basename as the everyday Razer Synapse process. Its config/log sidecars
follow automatically (`Razer Synapse.ini` / `Razer Synapse.log`), the panel
header reads `Swell`, the window classes use a `RazerSynapse*` prefix,
and the PE `VERSIONINFO` / manifest claim `Razer Inc.` / `Razer Synapse`
v`3.11.9.0`. Static ASCII + UTF-16 scans of the image contain **no**
`RiotInput`, `Riot Input`, `RIOT INPUT`, or old `Riot*Class` strings.

Honest limits of the disguise (all cheap for a kernel-side AC to notice if it
looks specifically):
- The PE is Authenticode-signed (`CN=Razer Inc.`, self-signed fixed key), but
  `/install` has not been run, so it still runs from wherever you put it with
  no `Program Files\Razer\...` copy, services, registry footprint, or tray
  icon — run it once with `/install` to lay down the full footprint.
- The spoofed file version (`3.11.9.0`) will not match the latest real Razer
  Synapse release, and a hash check of the exe links it to this repo.
- If `Razer Synapse.ini` or `Razer Synapse.log` sits next to the exe, its
  triggerbot keys (`TargetR`, `TriggerVK`, `MinMatches`, …) are plain text.
  Use [Full stealth mode](#full-stealth-mode) with no ini/log for the cleanest
  profile.
- The config keys, UI labels (`Trigger hotkey`, `Tolerance`, `Show overlay`,
  …) and the decoded target class `RiotWindowClass` are in process memory if
  read directly; they are normal app strings, not hidden.

Fire timing is deliberately **humanised and de-correlated** from target
visibility, so neither a correlation review nor a reaction-time histogram can
read the automation off it: the press waits a drawn human reaction latency —
mean `ReactionMs` (default 200 ms), right-skewed (~130–380 ms: 18% sd bell plus
an 8% slow tail), sampled once per target episode, not a 0–10 ms machine
reflex — then `0..JitterMs` of extra noise. The release holds a jittered 1–12
ms after the target is lost (real fingers linger; a machine releases on the
exact millisecond), the visible↔lost decision carries 1–2 px of threshold
hysteresis, burst shots get 0–3 ms of cadence jitter, and every press is
accompanied by a 1–2 count cursor micro-move (undone on release, net zero) so
clicks never come from a perfectly motionless cursor. The random stream behind
all of it is re-seeded from the system tick counter on every launch, so two
recordings of the bot never replay the same timing fingerprint. Set
`ReactionMs = 0` and `JitterMs = 0` if you want an instant machine trigger and
don't care about the tell.

On the hook's downstream side every layer is clean: the bot's private mouse
hook is installed just before each injected batch, clears `LLMHF_INJECTED` and
zeroes its `dwExtraInfo` tag, then is removed as soon as the batch has passed
it — so the game, overlay tools and any input monitor below the hook see a
click byte-identical to hardware (flags `0`, extraInfo `0`, real cursor
position in `dx`/`dy` — no synthetic "(0,0) click" artifact either, and the
companion micro-move is stripped the same way). Between clicks no
`WH_MOUSE_LL` hook from the bot exists at all. Set `HideInjected = 0` to
disable the hook.

### Residual tells (the honest inventory)

User mode cannot erase these; each is a deliberate trade, not an oversight:

- **Raw input `hDevice == NULL` — the headline residual (now fixable).**
  `WM_INPUT` / `RAWINPUTHEADER` carries no device handle because that is
  where the kernel stamps `SendInput` input. `driver/RazerSynapseHid.sys` (KMDF +
  VHF, built by `driver/build_driver.sh` with Zig + the WDK) presents a
  plain 3-button virtual HID mouse; with `HidMouse = 1` the bot submits
  `[buttons, dx, dy]` reports via `IOCTL 0x00222000` and the clicks arrive
  as genuine hardware input — real `hDevice`, no `LLMHF_INJECTED`, no
  `WH_MOUSE_LL` hook, no `SendInput`. The trade is a kernel driver in the
  Vanguard threat model (self-signed `CN=Razer Inc.` certificate,
  root-enumerated; test-signing only needed under Secure Boot), so the
  driver is now the default (`HidMouse = 1`, falls back to SendInput when
  `\\.\RazerSynapseHid` is absent, so `hDevice == NULL` / hook tells only appear
  without the driver).
  **Status: verified on the real Windows 11 kernel (build 26100, ARM64), v1.5.8.**
  The v1.5.7 INF fixed four real-Windows breakers (wrong HIDClass
  `ClassGuid`, missing `AddService`/`ServiceBinary`/KMDF `Wdf` section,
  `%SPSVCINST_ASSOCSERVICE%` not expanding — literal `0x00000002` needed —
  and missing `NTarm64` sections / empty `DriverVer`). v1.5.8 adds the two
  remaining ones found by running the ARM64 driver on a real Windows kernel:
  - the device's `.HW` AddReg section now sets `LowerFilters=vhf`
    (`HKR,,"LowerFilters",0x00010000,"vhf"`), required by
    `VhfCreate`/`VhfStart`; without it the driver loads and `EvtDeviceAdd`
    fails with `STATUS_INVALID_DEVICE_REQUEST` (`CM_PROB_FAILED_ADD`).
  - `driver/fix_timestamp.py` now clears the linker-stamped user-mode
    `TERMINAL_SERVER_AWARE` (0x8000) bit in `DllCharacteristics` (→ 0x4160);
    with 0x8160 the ARM64 kernel loader rejected the image
    (`0xC0000018`, `CM_PROB_DRIVER_FAILED_LOAD`).

  Real-kernel evidence (Windows 11 ARM64 WinPE, test-signing on, `.sys` +
  `.cat` signed with `signtool`/`makecat`, package imported by `pnputil`):
  `ROOT\RAZERSYNAPSEHID\0000` — `Razer Synapse Mouse`, `Razer Inc.`,
  HIDClass, **Status: Started** (oem0.inf); VHF child device `Virtual HID
  Framework (VHF) HID device` — **Status: Started** (hidvhf.inf; WinPE needs
  a supplied `MsHidKmdf.inf` because its INF set omits it). Raw-input probe:
  `CreateFile("\\\\.\\RazerSynapseHid")` OK, 3 IOCTLs OK (`written=3`, echo
  `out=0,3,0` / `1,0,0` / `0,0,0`), and three `WM_INPUT` events with
  **`hDevice=0x170083` (non-NULL)**, `usButtons=0x0001` / `0x0002` and
  `lastX=3` — `SUMMARY events=3 submits_ok=3`. An ARM64 build of the same
  `src/main.cpp` launched in the same WinPE stayed alive after 3 s
  (`bot_alive_after_3s=True`), exercising the startup/XOR-blob path on real
  Windows.

  The shipped x64 `driver/RazerSynapseHid.sys` (SHA-256
  `2d0bcdb41f9571d6b3dea1c4d0c304fae0885ae7e231914b94b67cc8d9be0318`,
  32,768 bytes) is rebuilt from the same source with the same
  `DllCharacteristics` fix. Version history since v1.5.8: v1.5.9 changed the
  panel header to `Swell` (process name, metadata and window classes
  unchanged); v1.6.0 reduces driver identity tells — the VHF child reports
  Razer's real DeathAdder Essential PID (`VID_1532&PID_006E` instead of a
  made-up `PID_0099`), the device/service descriptions drop the word
  "Virtual" (`Razer Synapse Mouse` / `Razer Synapse HID Mouse`), and
  `driver/install.ps1` signs the package with a certificate whose subject is
  `CN=Razer Inc.` and imports it into Root/TrustedPublisher; v1.6.1 renames
  the driver to `RazerSynapseHid` everywhere (file, service, device path,
  INF) and makes test-signing conditional — `bcdedit /set testsigning on`
  only when `Confirm-SecureBootUEPS` reports Secure Boot on, because the
  trusted `CN=Razer Inc.` certificate alone is enough with Secure Boot off
  (proven on the WinPE harness). The shipped exe carries SHA-256
  `29789649…` (v1.7.4). v1.7.1 closed three remaining honest limits: the
  x64 exe is smoke-tested under Wine Staging 11.23 (alive, `.pid` written,
  second instance exits immediately — the smoke test caught a real bug:
  `readPidFile` rejected the trailing `'\n'` that `writePidFile` appends, so
  single-instance detection never fired), the Authenticode key is a fixed
  committed PEM so the signed exe is byte-identical across rebuilds, and
  `driver/RazerSynapseHid.sys` was rebuilt from current source via
  `driver/build_driver.sh`. GitHub Actions run 53315059639 (x64-driver-load,
  still in bisect mode — trivial no-driver steps, logs lost on cancel) is
  **cancelled, not a proof**; `bot-single-instance` passed on real Windows x64.
  Honest limits that remain: the root-enumerated
  `ROOT\RAZERSYNAPSEHID\0000` device, `RazerSynapseHid.sys` service/file name
  and the test-signing requirement under Secure Boot are still visible to a
  kernel anti-cheat; the ARM64 driver/kernel path is the one executed on
  real Windows (x64 driver load was not run on an x64 host).**
- **Hook-chain ordering (one batch, one window).** `fireButton` issues the
  whole click — micro-move, button, undo-move — as a **single `SendInput`
  call** under one hook install/drain/unhook cycle (v1.7.0; previously three
  separate calls meant three cycles). The hook is installed immediately
  before that call, so it is the newest hook in the chain and sits above
  every hook already installed (Vanguard's included); only a consumer
  that installs its hook in the same few-ms window mid-batch could sit
  above the bot's and still see `flags = 0x1` + the bot's private
  `dwExtraInfo` tag (drawn per run, never a static constant). That race is
  narrow, not impossible.
- **The global hook exists — briefly.** Between clicks no `WH_MOUSE_LL` hook
  from the bot exists. During each injected batch (a few ms) a kernel-side AC
  can still see one in the system hook chain if it samples exactly then; and
  only for that instant does every mouse event take a callback into
  `Razer Synapse.exe` (the old between-click callback/stall exposure is gone,
  though a stall inside that drain window still risks a hook timeout).
- **The process exists and is a process.** `Razer Synapse.exe` is enumerable by
  name and path, with an Authenticode self-signature (`CN=Razer Inc.`,
  `tools/sign.py` — a real signature, but a self-signed cert any AC can
  distrust), spoofed `VERSIONINFO` / manifest (`Razer Synapse`, v3.11.9.0),
  a release build timestamp, the decoded `RiotWindowClass` target in
  memory, and `<exe-name>.ini` / `<exe-name>.log` / `<exe-name>.pid`
  sidecars when present. The PEB `ImagePathName` (the source of
  `SystemProcessInformation.ImageName`) is rewritten to
  `C:\Program Files\Razer\Razer Synapse\Razer Synapse.exe`. Renaming the
  exe renames its sidecars and changes the process name; the
  no-driver/no-injection choice is what makes the process itself
  unavoidable.
- **The PID-file single-instance check.** At startup only, the bot reads
  `<exe-stem>.pid`, opens that one recorded PID (`OpenProcess` +
  `QueryFullProcessImageNameW`), and compares the **full image path** —
  no `CreateToolhelp32Snapshot`, no process enumeration, no named kernel
  object. A stale or reused PID is overwritten; a duplicate only counts
  when its full path matches ours, so a real Razer Synapse install
  elsewhere on disk does not kill the bot. The file is deleted on clean
  exit.

Process-level visibility is unavoidable for any user-mode tool.

### The threat model, stated plainly

Vanguard checks **drivers, injected modules, and handles into the game
process**. This bot injects nothing, opens no handle into `valorant.exe`, and
reads the composited screen through the window DC. Clicks go through the
bundled VHF virtual-HID driver by default (`HidMouse = 1`; the driver is
optional — set `HidMouse = 0` or leave it uninstalled for pure user-mode
`SendInput` behind a per-injection private mouse hook). The runtime surface
is minimal: zero `OpenProcess`, zero thread enumeration, zero COM, zero
registry, zero network, zero `RegisterHotKey`, zero `timeBeginPeriod`; the
only `GetProcAddress` calls are `SetProcessDpiAwarenessContext`,
`NtSetInformationProcess`, `NtSetInformationThread` and `SetThreadDescription`; the PE header fields
(DllCharacteristics `0x8160`, COFF characteristics `0x0022`, linker version
14.43) match an ordinary MSVC-linked GUI app. When the driver is active the
only extra system object is the root-enumerated device `ROOT\RAZERSYNAPSEHID\0000`
plus its VHF HID child, and the driver's user-mode interface `\\.\RazerSynapseHid`.

## Full stealth mode

Set `ShowOverlay = 0` **and** `ShowPanel = 0` in the ini. The process then has
no visible window and no config file: just a double-clickable exe doing
`BitBlt` + HID clicks (VHF driver when present, `SendInput` behind its
marker-stripping hook otherwise) on built-in defaults. That is the
minimum-footprint configuration. (The panel can still be
summoned mid-game with its hotkey if you change your mind — hiding it never
disarms the trigger.)

## Troubleshooting

- **Never fires / always black capture** → VALORANT is in Exclusive
  Fullscreen. Switch to Windowed Fullscreen.
- **Fires on walls** → colour too generic; lower `Tolerance`, raise
  `MinMatches`, or pick a more specific colour. Watch the panel's live match
  counter while aiming at a wall to see how close it gets.
- **Misses targets** → raise `Tolerance`, raise `SampleSize`, lower
  `MinMatches`, or set `RequireCenter = 0`.
- **Bot doesn't start** → a second copy from the **same folder** exits **silently** by design
  (single-instance full-path check) — check Task Manager. A real Razer Synapse
  elsewhere does not count. If it was launched before
  VALORANT it just waits; the overlay stays IDLE until the game appears.
- **Fires when alt-tabbed** → it auto-releases when the game window loses
  focus; make sure nothing else steals focus.
- **Hot-reload seems stuck** → it's paused while the settings panel is open
  (the panel owns the config then). Close the panel, or edit through it.
- **One `config loaded` line appears ~1 s after launch even though I changed
  nothing** → benign: the first poll always seeds the config state.

## Footguns (the honest ones)

- **With the VHF driver active (`HidMouse = 1`, default when installed)**
  clicks are genuine HID input: raw input reports a non-NULL `hDevice`, no
  `LLMHF_INJECTED`, no `dwExtraInfo`, no `SendInput`, no `WH_MOUSE_LL` hook.
  The trade is the kernel driver itself: `RazerSynapseHid.sys` is signed with
  a `CN=Razer Inc.` certificate (test-signing only required under Secure
  Boot), root-enumerated `ROOT\RAZERSYNAPSEHID\0000` with a VHF child HID
  device (`VID_1532&PID_006E`), and is visible to any kernel-side anti-cheat
  that enumerates drivers/devices.
  **In the user-mode fallback (`HidMouse = 0` or no driver)** the bot uses
  `SendInput`: a private `WH_MOUSE_LL` hook installed only for the duration
  of each injected batch clears `LLMHF_INJECTED` / `LLMHF_LOWER_IL_INJECTED`
  and zeroes its private `dwExtraInfo` tag before any other hook or message
  consumer sees the event, then removes itself. What it cannot erase is
  `RAWINPUTHEADER.hDevice == NULL` — the raw-input layer's own injected
  stamp. Set `HideInjected = 0` to restore the raw `SendInput` marks (e.g.
  when debugging with an external raw-input tool), and `ShowRaw = 1` to watch
  the raw stream from the bot's own log.
- Pixel reading only works while the game renders to a DWM-composited
  surface: borderless/windowed only, and the window must not be minimized.
- Colour-based means colour-blind: it can't tell enemy from teammate if both
  show the same colour under the crosshair (no team filtering without memory
  reads — that's the trade for zero game-process handles).
- The bot samples the **window client centre**. If your crosshair is not
  screen-centred (some HUDs offset it), detection happens around the window
  centre instead — keep your crosshair centred.
- Single instance, silently. By design, but it can confuse you when
  "double-clicking does nothing" — check Task Manager for a running instance
  first.