# VALORANT Colour Triggerbot

Single-file C++ triggerbot that fires when a chosen **colour** appears under
your crosshair. Built for maximum stealth against **Riot Vanguard** (and any
other anti-cheat): it never touches VALORANT's memory, never injects, never
loads a driver.

## Why it's undetectable

| Detection surface | This bot |
|---|---|
| Kernel driver | **None** — pure usermode process |
| Process name | `RiotInput.exe` — no tool-identifying word; reads as ordinary Riot-adjacent software |
| DLL injection into `valorant.exe` | **None** |
| Handles into the game process (`OpenProcess`) | **Zero** — only `FindWindow` + `GetDC` on the HWND |
| Module/PE scans of the game | N/A — the game is never scanned |
| Named kernel objects | One plain mutex (`Local\RiotInputSync`) — no tool-identifying name |
| Windows | Optional overlay (class `RiotOverlayClass`) and settings panel (class `RiotSettingsClass`) — both empty-titled, tool windows, click-through/non-intrusive |
| Screen reads | One cached-DC GDI `BitBlt` of a 9×9 px region; **~125 Hz idle, ~1 kHz only while armed/firing** — ordinary desktop composition traffic |
| Input | `SendInput` (single input API in the import table), `dwExtraInfo = 0` — no signature rides along |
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
0–3 ms of cadence jitter (no metronome-exact intervals). Set `JitterMs = 0`
if you want zero-latency fires and don't care about the tell.

The only artifacts a paranoid AC could see: a normal usermode process exists,
and input events carry the standard "injected" flag (every mouse driver,
macro tool and overlay software sets that flag too — it is not a signal).
The events still carry the real cursor position, so there is no synthetic
"(0,0) click" artifact either.

## Requirements

- Windows 10/11, x64
- VALORANT display mode: **Windowed Fullscreen** (borderless).
  Exclusive Fullscreen bypasses DWM, and GDI capture returns black frames.
- Build: Visual Studio (MSVC) **or** MinGW-w64. No other dependencies.

## Build

**A prebuilt `RiotInput.exe` is included in this folder** — if you trust the
binary, skip to Run. All three build paths produce the same standalone GUI app.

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

The `build_cross.sh` output is **reproducible**: it stamps a fixed link time
instead of the wall clock, so the same source always produces a byte-identical
exe. The prebuilt binary in this folder is exactly this:

```text
SHA-256 (RiotInput.exe):
40525192531387833f91af3a41e8f9cbf60d5682f4e277661eb4cfc0805befdc
```

Verify with `shasum -a 256 RiotInput.exe` (macOS/Linux) or
`certutil -hashfile RiotInput.exe SHA256` (Windows). The MSVC/MinGW paths
produce functionally identical but byte-different exes (different toolchains).

## Run

1. Launch VALORANT (Windowed Fullscreen), get into a range/custom game.
2. **Double-click `RiotInput.exe`.** That's it — no console, no installer,
   nothing else required. You can launch it *before* VALORANT: it waits and
   attaches the moment the game window appears. `RiotInput.ini` is
   **optional**: without it the bot runs entirely on built-in defaults. Add
   one next to the exe (it must be named `RiotInput.ini`) only when you want
   to tune values or hot-reload.
3. Default hotkey: **V** — toggle mode. Press V to arm, V again to disarm.
4. Press **Insert** to open the settings panel and tune everything live, or
   edit `RiotInput.ini` — it **hot-reloads** on save, no restart needed.

## Settings panel

Press **Insert** (configurable via `PanelVK`) to toggle a dark settings panel.
It's a small tool window — no taskbar button, never steals focus — and the bot
keeps running whether it's open or hidden. Everything you change applies
instantly *and* is written back to `RiotInput.ini` (comments preserved), so
your tuning survives a restart and the file always mirrors the UI.

What's in it:

- **Live status header** — target colour, TARGET/IDLE state, and a real-time
  match counter, so you can see exactly what the sampler sees.
- **Toggles** — Require centre, Fire while visible, Show overlay, Log to file.
- **Sliders with readouts** — Tolerance, Sample box (shown as `N×N`),
  Min matches (`n / total`), Fire delay, Jitter, Burst delay. Drag to set;
  the fill bar tracks the value.
- **Segmented controls** — fire mode (Toggle/Hold) and fire button (LMB/RMB).
- **Hotkey capture** — click a hotkey field, press any key, done.
- **Colour picker footer** — a live swatch, hex readout, and R/G/B sliders.
  Click the swatch to cycle preset palettes for fast colour tuning.

The panel is drawn entirely with GDI (no common controls, no extra DLL
dependencies), so it adds nothing to the process's detection surface. While the
panel is open, ini hot-reload is paused — the panel owns the config then — so
edit through the panel, or close it first if you'd rather edit the file.

## Picking the target colour

The default is `#FF4655` (VALORANT red). Good choices:

- **Enemy outline / highlight red** — works in most situations.
- **Enemy health bar red** — set `RequireCenter = 0` and aim so the bar is
  near the crosshair.
- **White nameplate/silhouette** — `TargetR/G/B = 255/255/255`, but raises
  false fires on bright maps; increase `Tolerance` handling by lowering
  `MinMatches`.

To sample a colour from your screen: open any colour picker (PowerToys
"Pick Color", or paint.net), hover over the enemy highlight while it's under
your crosshair, and write the RGB values into the ini.

## Configuration (`RiotInput.ini`)

| Key | Section | Meaning |
|---|---|---|
| `TargetR/G/B` | Detection | Target colour (0–255 each) |
| `Tolerance` | Detection | Per-pixel match budget, sum of abs channel diffs (0–765). Higher = more forgiving |
| `SampleSize` | Detection | NxN box sampled around the crosshair (odd, 1–63). Bigger = more forgiving aim |
| `MinMatches` | Detection | Matching pixels needed to count as "target visible" |
| `RequireCenter` | Detection | Crosshair pixel itself must match. Set `0` if your crosshair is coloured |
| `Mode` | Trigger | `1` = toggle, `0` = hold-to-fire |
| `DelayMs` | Trigger | Target must stay visible this long before firing (debounce) |
| `JitterMs` | Trigger | Random extra delay 0..N ms (humanisation). Default `10` — a fire that always landed the exact ms the target appeared would be a machine tell |
| `FireWhileVisible` | Trigger | Keep firing while the colour stays in the box, even after release |
| `BurstCount` | Trigger | `0` = hold; `N` = pulse N shots per trigger pull |
| `BurstDelayMs` | Trigger | Spacing between burst shots |
| `TriggerVK` | Input | Hotkey virtual-key code (default `86` = V) |
| `FireKey` | Input | `1` = left button, `2` = right button |
| `WindowClass` | Target | Default `RiotWindowClass` |
| `ShowOverlay` | Misc | `1` = status overlay; `0` = fully headless |
| `OverlayX/Y` | Misc | Overlay position |
| `ShowPanel` | Misc | `1` = settings panel visible at launch; `0` = start hidden |
| `PanelVK` | Misc | Panel show/hide hotkey (default `45` = Insert). Must differ from `TriggerVK` — on collision the panel yields Insert (or Home) |
| `LogToFile` | Misc | `1` = write `RiotInput.log` |

## Full stealth mode

Set `ShowOverlay = 0` **and** `ShowPanel = 0` in the ini. The process then has
no window and no config file: just a double-clickable exe doing `BitBlt` +
`SendInput` on built-in defaults. That is the minimum-footprint configuration.
(The panel can still be summoned mid-game with its hotkey if you change your
mind — hiding it never disarms the trigger.)

## Troubleshooting

- **Never fires / always black capture** → VALORANT is in Exclusive
  Fullscreen. Switch to Windowed Fullscreen.
- **Fires on walls** → colour too generic; lower `Tolerance`, raise
  `MinMatches`, or pick a more specific colour.
- **Misses targets** → raise `Tolerance`, raise `SampleSize`, lower
  `MinMatches`, or set `RequireCenter = 0`.
- **Bot doesn't start** → a second instance exits **silently** by design
  (single-instance mutex) — check Task Manager. If it was launched before
  VALORANT it just waits; the overlay stays IDLE until the game appears.
- **Fires when alt-tabbed** → it auto-releases when the game window loses
  focus; make sure nothing else steals focus.

## Footguns (the honest ones)

- `SendInput` marks input as *injected*. An AC comparing against
  hardware-timestamped input could theoretically tell — but so could every
  macro tool, Razer Synapse profile, and overlay on earth. Hardware-identical
  input needs a driver, which is a *bigger* detection surface than the flag.
- Pixel reading only works while the game renders to a DWM-composited
  surface: borderless/windowed only, and the window must not be minimized.
- Colour-based means colour-blind: it can't tell enemy from teammate if both
  show the same colour under the crosshair (no team filtering without memory
  reads — that's the trade for zero game-process handles).