# BENTO UI Simulation Harness

Run the **real firmware UI** on your laptop, in a window, in seconds.


The UI layer (`firmware/modules/bento_ui`) is compiled for Zephyr's
`native_sim` board with an SDL display, so the Home screen, Wi-Fi page,
sensor tiles and Thai text you see here are produced by **the same source
files that run on the PSoC™ Edge E84 board** — not a mock-up. Only the
bottom of the stack differs: drivers, the secure image and the multicore
boot stay on real silicon.

```
        same UI source (firmware/modules/bento_ui)
                    │
        ┌───────────┴────────────┐
        ▼                        ▼
   app_cm55                  app_sim
   CM55 + GFXSS/MIPI-DSI     native_sim + SDL
   FT5406 touch              mouse as touch
   real sensors, real WiFi   scripted feeds, sim radio
        │                        │
   the board's LCD          a window on your laptop
```

## Why

| | On the board | With the harness |
|---|---|---|
| See a UI change | build + flash + reboot, ~15 min | seconds |
| Hardware needed | Dev Kit + probe + cables | none |
| Failure modes | probe drops, dark panel, wedged touch | none — it is a process |
| Wi-Fi page testing | needs a real AP | scripted radio, 8 fake networks |
| Regression testing | manual, by eye | robot tour + screenshots in CI |

The LVGL object heap is pinned to the **same 96 KB** the CM55 uses, so
heap-exhaustion bugs (the class that once froze the Wi-Fi page on silicon)
reproduce here first.

## Requirements

**Docker Desktop.** That is all — the toolchain, west, SDL, an X server and
image conversion all live in the container image.

Optional, for the interactive window on macOS: **XQuartz**
(`brew install --cask xquartz`). Without it, use `vnc` mode.

## Quick start

```bash
./sim/sim.sh doctor     # what is installed, what is missing
./sim/sim.sh setup      # build the image + fetch Zephyr (one-time, ~1 GB)
./sim/sim.sh window     # the UI, live
```

First `setup` takes a few minutes. After that a rebuild is seconds.

## Commands

| Command | What it does |
|---|---|
| `sim.sh doctor` | Check environment, print what to fix |
| `sim.sh setup` | Build the container image and fetch the Zephyr workspace |
| `sim.sh window` | **Live UI window** — mouse is the touchscreen (daily driver) |
| `sim.sh vnc` | Live UI over VNC — no X server needed, works everywhere |
| `sim.sh shot [file]` | Headless screenshot → PNG (default `sim_shot.png`) |
| `sim.sh tour [dir]` | Run the scripted Wi-Fi robot tour, save PNGs |
| `sim.sh video [file]` | Record the robot opening every menu page → MP4 (needs host ffmpeg). Plays a countdown first — `SIM_COUNTDOWN=8` to lengthen it |
| `sim.sh build` | Compile only |
| `sim.sh shell` | Interactive shell inside the build container |
| `sim.sh clean` | Delete build output (keeps the Zephyr workspace) |

### XQuartz on macOS — handled automatically

`sim.sh window` enables XQuartz's TCP listener, starts it, and grants the
Docker VM access on your behalf. It also forces SDL's software renderer,
because XQuartz cannot serve GLX over TCP (`failed to create drisw screen`).

If XQuartz is not installed, or you would rather not run an X server,
`./sim/sim.sh vnc` needs nothing at all: connect to `vnc://localhost:5900`
(macOS: Finder → **⌘K** → paste the URL).

## Daily workflow

```bash
# 1. edit any UI file, e.g. firmware/modules/bento_ui/src/page_home.c
# 2. see it:
./sim/sim.sh window
```

Only the changed files rebuild, so the window comes back in seconds.

## The robot: scripted tours

`sim.sh tour` drives the UI with no human attached — swipes to the Wi-Fi
card, opens it, waits for the scan, picks a network, presses Connect, and
screenshots each step.

The pointer **glides** rather than teleporting: it eases from wherever it last
was to the next target with smoothstep timing, dwells before pressing, and is
drawn as a cyan ring that fills on contact. A tap that jumps straight to its
target and back reads as a machine poking the screen; this reads as one
continuous hand, which is what makes a recording watchable. The marker has to be
drawn by the harness because LVGL's own indev cursor lives on the system layer,
which no frame grab renders.

`SIM_COUNTDOWN=<seconds>` shows a "Recording in N" overlay before the tour
starts, so an external screen recorder can be armed in time; `sim.sh video` sets
it to 5 by default. This is the primitive the CI job
(`.github/workflows/ui-sim.yml`) uses as a UI regression gate.

Scenarios are **tables, not code** — add a row in
[`firmware/app_sim/src/sim_scenario.c`](../firmware/app_sim/src/sim_scenario.c):

```c
{ 2000, SIM_EV_TAP,      "204,405" },                 /* tap a point       */
{ 3000, SIM_EV_SWIPE,    "700,400,120,400" },         /* drag              */
{ 4000, SIM_EV_SNAPSHOT, "builds/sim-app/my.xwd" },   /* capture the window */
{ 5000, SIM_EV_NET,      "{\"evt\":\"bento.net.ready\"}" },
{ 6000, SIM_EV_CONSOLE,  "<span class=ok>hello</span>" },
```

Pick a timeline with `SIM_SCENARIO=boot|wifi|pots|pages`.

**Coordinates are display space (0..799 x 0..479), not screenshot pixels.** The
SDL window is 900x560 with the panel centred inside it, so a position read off a
capture is display + (50, 40). Injecting screenshot coordinates unchanged still
hits big targets like the menu cards — which makes the mistake look like it
works — but misses the 80x36 Home button every time.

Synthetic sensor values (the sine waves feeding the gauges) live in
[`sim_feed.c`](../firmware/app_sim/src/sim_feed.c); they go through the same
public `bento_ui_feed_sensor()` API the real sensor thread uses on the CM55.

## The fake radio

`CONFIG_BENTO_IPC_TRANSPORT_SIM` swaps the CM33↔CM55 shared-memory rings for
an in-process scripted radio
([`bento_ipc_sim.c`](../firmware/modules/bento_ipc/src/bento_ipc_sim.c)).
A scan request comes back ~1.2 s later as a canned 8-network table, delivered
as **real chunked protocol frames** (3 networks per message — the exact split
the silicon transport performs), so the page's reassembly and rendering code
is bit-for-bit what runs on hardware. Connect walks
`CONNECTING → CONNECTED` with IP and NTP time, which also lights the top-bar
clock.

Edit the network list in that file to test different signal strengths,
security types or an empty scan.

## What this does NOT replace

Real drivers (GFXSS/MIPI-DSI, AutAnalog SAR, FT5406), TrustZone and the
secure boot chain, the multicore release sequence, real radio behaviour —
all of that is still verified on silicon. The harness exists to take **UI
work** off the critical path, not to simulate the product.

## Layout

```
sim/
├── sim.sh          one-stop runner (this is the entry point)
├── Dockerfile      the Linux build environment
├── README.md       this file
└── workspace/      Zephyr checkout, created on demand (git-ignored)

firmware/app_sim/   the Zephyr application itself
├── prj.conf        LVGL config mirrored from app_cm55 (RGB565, 96 KB heap)
├── boards/         native_sim overlay: 800x480 to match the panel
└── src/            main, synthetic feeds, scenario player, snapshot
```

`app_sim` lives beside `app_cm55` and `app_cm33_*` because it is a Zephyr
application built from the same module tree; this folder holds the
*environment* that runs it.

## Moving to another machine

Clone the repository, install Docker, run `./sim/sim.sh setup`. The Zephyr
workspace is fetched at the pinned SHA from `firmware/west.yml`, so every
machine builds the same tree. If you already have a `~/zephyr-pse84`
checkout it is reused automatically; override with `SIM_WS=/path/to/ws`.

## Troubleshooting

| Symptom | Fix |
|---|---|
| `Docker is installed but not running` | Start Docker Desktop |
| `Error on SDL_Init (x11 not available)` | XQuartz is not running or not listening — `sim.sh window` fixes this itself; if it persists, quit XQuartz fully and retry, or use `vnc` |
| `failed to create drisw screen` / GLX error | Stale command line — use `sim.sh window`, which sets `SDL_RENDER_DRIVER=software` |
| `Failed to create SDL renderer` | No display available — use `vnc` or `shot` |
| Rebuild picks up nothing | `./sim/sim.sh clean` then build again |
| Want a fresh Zephyr tree | delete `sim/workspace/` and re-run `setup` |
