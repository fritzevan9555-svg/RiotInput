# VALORANT Colour Triggerbot

Single-file C++ triggerbot that fires when a chosen **colour** appears under
your crosshair. Built for maximum stealth against **Riot Vanguard** (and any
other anti-cheat): it never touches VALORANT's memory, never injects, never
loads a driver.

![RiotInput settings panel](docs/img/panel.png)

*The settings panel — dark tool window, live status header, sliders with
readouts, and a colour picker that re-tints the whole UI.*

## Table of contents

- [Gallery](#gallery)
- [Quick start](#quick-start)
- [Settings panel](#settings-panel)
- [Status overlay](#status-overlay)
- [How detection works](#how-detection-works)
- [Picking the target colour](#picking-the-target-colour)
- [Configuration reference](#configuration-reference-riotinputini)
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
| Header | `RIOT INPUT` title, live **TARGET/idle** status chip, real-time match counter (`17 px` in the shot), close button |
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

1. **Get the exe.** Download `RiotInput.exe` from the
   [v1.2.5 release](https://github.com/fritzevan9555-svg/RiotInput/releases/tag/v1.2.5),
   or take the prebuilt copy in this folder, or build it yourself (see below).
2. **Set VALORANT to Windowed Fullscreen** (borderless). Exclusive Fullscreen
   bypasses DWM and GDI capture returns black frames — the single most common
   "it never fires" cause.
3. **Double-click `RiotInput.exe`.** No console, no installer, no admin
   rights. You can launch it *before* VALORANT — it waits and attaches the
   moment the game window appears.
4. **Press `V`** to toggle the trigger on/off. **Press `Insert`** to open the
   settings panel and tune everything live.

That's it. `RiotInput.ini` is **optional**: without it the bot runs entirely
on built-in defaults. Add one next to the exe (it must be named
`RiotInput.ini`) only when you want to tune values or hot-reload.

## Settings panel

Press **Insert** (configurable via `PanelVK`) to toggle a dark settings panel.
It's a small tool window — no taskbar button, never steals focus — and the bot
keeps running whether it's open or hidden. Everything you change applies
*instantly* **and** is written back to `RiotInput.ini` (comments preserved),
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
| Log to file | on/off | Write `RiotInput.log` next to the exe (diagnostics) |
| Fire button | LMB / RMB | Which mouse button the bot presses |
| Trigger hotkey | any key | Click the field, press any key — done (capture mode) |
| Tolerance | 0–765 | Per-pixel match budget: `\|dR\|+\|dG\|+\|dB\| ≤ Tolerance`. Higher = more forgiving |
| Sample size | 1–63 (odd) | The NxN box sampled around the crosshair, shown as `9×9`. Bigger = more forgiving aim |
| Min matches | 1–box² | Matching pixels needed to count as "target visible", shown as `3 / 81` |
| Delay | 0–2000 ms | Target must stay visible this long before firing (debounce) |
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
5. **Fire** — `SendInput` press/release. The press lands a jittered
   `DelayMs + 0..JitterMs` after the target appears; the release holds a
   jittered **1–12 ms** after the target is lost (real fingers linger; a
   machine releases on the exact millisecond). The holdover is cancelled
   instantly if the target re-acquires, and bypassed on alt-tab.

Cadence: **~125 Hz idle, ~1 kHz only while armed/firing** — ordinary desktop
composition traffic, not a suspicious fixed-rate sampler. Burst shots get
0–3 ms of cadence jitter (no metronome-exact intervals).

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

## Configuration reference (`RiotInput.ini`)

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
| `DelayMs` | Trigger | `0` | Target must stay visible this long before firing (debounce, 0–2000) |
| `JitterMs` | Trigger | `10` | Random extra delay 0..N ms (humanisation + de-correlation). `0` = zero-latency fires |
| `FireWhileVisible` | Trigger | `0` | Keep firing while the colour stays in the box, even after release |
| `BurstCount` | Trigger | `0` | `0` = hold; `N` = pulse N shots per trigger pull |
| `BurstDelayMs` | Trigger | `90` | Spacing between burst shots (clamped 10–1000) |
| `TriggerVK` | Input | `86` (V) | Hotkey virtual-key code. Common: 86=V, 88=X, 66=B, 17=Q, 16=E, 123=F12 |
| `FireKey` | Input | `1` | `1` = left button, `2` = right button |
| `HideInjected` | Input | `1` | `1` = a private mouse hook strips the injection markers off the bot's own events before other apps see them. `0` = leave `SendInput`'s marks intact (useful when debugging with a raw-input tool) |
| `ShowRaw` | Input | `0` | `1` = a hidden window logs every raw-input mouse event to `RiotInput.log` (needs `LogToFile = 1`) — lets you verify the raw-input layer from the bot's own log |
| `WindowClass` | Target | `RiotWindowClass` | Default is correct for VALORANT |
| `ShowOverlay` | Misc | `0` | `1` = status overlay; `0` = fully headless |
| `OverlayX/Y` | Misc | `20/20` | Overlay position |
| `ShowPanel` | Misc | `0` | `1` = settings panel visible at launch; `0` = start hidden (Insert summons it) |
| `PanelVK` | Misc | `45` (Insert) | Panel show/hide hotkey. Must differ from `TriggerVK` — on collision the panel yields Insert (or Home) |
| `LogToFile` | Misc | `0` | `1` = write `RiotInput.log` next to the exe |

## Building from source

**A prebuilt `RiotInput.exe` is included in this folder** — if you trust the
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

Produces `RiotInput.exe` in the project root: a **standalone GUI app** — no
console window, no runtime dependencies (MSVC links the CRT statically via
`/MT`, MinGW builds with `-static`, the Zig cross-build uses the UCRT api-sets
that ship with Windows 10/11), dead code stripped. You can rename the exe
freely; nothing depends on its own name.

The shipped exe was verified end-to-end under Wine: window discovery → colour
sampling of the exact target pixel → hotkey toggle → `SendInput` fire → clean
exit, repeated across multiple runs with zero failures or warnings.

### Reproducible builds

The `build_cross.sh` output is **reproducible**: it stamps a fixed link time
instead of the wall clock (plus a handful of other determinism measures —
debug-directory scrub, `.buildid` merge, normalised COFF timestamp, real
checksum computed last), so the same source always produces a byte-identical
exe. The prebuilt binary in this folder is exactly this:

```text
SHA-256 (RiotInput.exe):
aa8a6450ebb5bcedf7a4ec8e509afa6235e044bd1406d825b5492f48fd21690f
```

Verify with `shasum -a 256 RiotInput.exe` (macOS/Linux) or
`certutil -hashfile RiotInput.exe SHA256` (Windows). The same hash is
published as the v1.2.5 release asset digest — the binary you download is
provably the binary that passed the test suite. The MSVC/MinGW paths produce
functionally identical but byte-different exes (different toolchains).

## Stealth under Vanguard

| Detection surface | This bot |
|---|---|
| Kernel driver | **None** — pure usermode process |
| Process name | `RiotInput.exe` — no tool-identifying word; reads as ordinary Riot-adjacent software |
| DLL injection into `valorant.exe` | **None** |
| Handles into the game process (`OpenProcess`) | **Zero** — only `FindWindow` + `GetDC` on the HWND |
| Module/PE scans of the game | N/A — the game is never scanned |
| Named kernel objects | One plain mutex (`Local\RiotInputSync`) — no tool-identifying name |
| Windows | Optional overlay (class `RiotOverlayClass`) and settings panel (class `RiotSettingsClass`) — both empty-titled, tool windows, click-through/non-intrusive. With `ShowRaw = 1`, also a hidden raw-input diagnostic window (class `RiotInputClass`, never shown) |
| Screen reads | One cached-DC GDI `BitBlt` of a 9×9 px region; **~125 Hz idle, ~1 kHz only while armed/firing** — ordinary desktop composition traffic |
| Input | `SendInput` + one private `WH_MOUSE_LL` hook that strips the injection marks off the bot's own events: downstream consumers (game, overlays, any AC input monitor) see flags `0` / `dwExtraInfo = 0`, byte-identical to a generic USB mouse. The one residual tell is raw input's `hDevice == NULL` — the system's own injected stamp, erasable only by a driver |
| Console | None — GUI subsystem, no console window |

Even the tool's identifier strings — the `Local\RiotInputSync` mutex, the
`RiotOverlayClass` / `RiotSettingsClass` window classes — never exist as
literals in the exe: they are stored XOR-encoded and decoded onto the stack at
use time, so a `strings` scan of the binary reveals no tool-identifying names
(just the generic `RiotInput` product metadata, which reads as ordinary Riot
software anyway).

Fire timing is deliberately **de-correlated** from target visibility, so a
behavioural review can't read the automation off a perfect correlation: the
press lands a jittered `JitterMs` (default 10) after the target appears, the
release holds a jittered 1–12 ms after the target is lost (real fingers
linger; a machine releases on the exact millisecond), the visible↔lost
decision carries 1–2 px of threshold hysteresis (the edge smears across a
few match counts instead of flipping on one fixed bar), and burst shots get
0–3 ms of cadence jitter (no metronome-exact intervals). The random stream
behind all of it is re-seeded from the system tick counter on every launch,
so two recordings of the bot never replay the same timing fingerprint. Set
`JitterMs = 0` if you want zero-latency fires and don't care about the tell.

The only artifacts a paranoid AC could see: a normal usermode process exists,
and raw-input events carry `hDevice == NULL` — the raw layer's own "this came
from `SendInput`" stamp, which no user-mode API rewrites (only a virtual
driver could). Every layer above that is clean: the bot's private mouse hook
clears `LLMHF_INJECTED` and zeroes its `dwExtraInfo` tag before the rest of
the chain runs, so the game, overlay tools and any input monitor see a click
byte-identical to hardware (flags `0`, extraInfo `0`, real cursor position in
`dx`/`dy` — no synthetic "(0,0) click" artifact either; the cursor itself never
moves). Hook-chain order is the one uncontrollable detail: consumers that run
*above* the bot's hook in the chain see the marks, consumers below see clean
events. Set `HideInjected = 0` to disable the hook.

### The threat model, stated plainly

Vanguard checks **drivers, injected modules, and handles into the game
process**. It does not meaningfully inspect other user-mode PEs on the
system. This bot sits entirely outside those three surfaces: it loads no
driver, injects nothing, and opens no handle into `valorant.exe` — it reads
the composited screen through the window DC and writes clicks through
`SendInput` behind one private mouse hook, exactly like every overlay, macro
tool and remote-desktop client on your machine. The runtime surface backs this
up: zero `OpenProcess`, zero thread enumeration, zero COM, zero registry, zero
network, zero `RegisterHotKey`, zero `timeBeginPeriod`; the sole
`GetProcAddress` is `SetProcessDpiAwarenessContext`; the PE header fields
(DllCharacteristics `0x8160`, COFF characteristics `0x0022`, linker version
14.43) match an ordinary MSVC-linked GUI app.

## Full stealth mode

Set `ShowOverlay = 0` **and** `ShowPanel = 0` in the ini. The process then has
no visible window and no config file: just a double-clickable exe doing
`BitBlt` + `SendInput` (behind its marker-stripping hook) on built-in
defaults. That is the minimum-footprint configuration. (The panel can still be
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
- **Bot doesn't start** → a second instance exits **silently** by design
  (single-instance mutex) — check Task Manager. If it was launched before
  VALORANT it just waits; the overlay stays IDLE until the game appears.
- **Fires when alt-tabbed** → it auto-releases when the game window loses
  focus; make sure nothing else steals focus.
- **Hot-reload seems stuck** → it's paused while the settings panel is open
  (the panel owns the config then). Close the panel, or edit through it.
- **One `config loaded` line appears ~1 s after launch even though I changed
  nothing** → benign: the first poll always seeds the config state.

## Footguns (the honest ones)

- `SendInput` marks input as *injected*, and this bot erases that mark
  everywhere user mode can reach: a private `WH_MOUSE_LL` hook clears
  `LLMHF_INJECTED` / `LLMHF_LOWER_IL_INJECTED` and zeroes its private
  `dwExtraInfo` tag before any other hook or message consumer sees the event.
  What it cannot erase is `RAWINPUTHEADER.hDevice == NULL` — the raw-input
  layer's own injected stamp. Giving injected events a real device handle
  needs a virtual driver, which is a *bigger* detection surface than the
  field. Set `HideInjected = 0` to restore the raw `SendInput` marks (e.g.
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