#!/usr/bin/env bash
#
# BENTO UI simulation harness — one-stop runner.
#
# Runs the firmware's UI layer (modules/bento_ui) on Zephyr's native_sim with
# an SDL window, so UI work takes seconds instead of a build+flash cycle on
# silicon. Everything happens inside a container: a fresh machine needs only
# Docker and this repository.
#
#   ./sim/sim.sh doctor     check the environment, explain what is missing
#   ./sim/sim.sh setup      build the image and fetch the Zephyr workspace
#   ./sim/sim.sh window     live UI window (XQuartz / native X11)   <- daily use
#   ./sim/sim.sh vnc        live UI window over VNC (no X server needed)
#   ./sim/sim.sh shot [f]   headless screenshot -> PNG (default sim_shot.png)
#   ./sim/sim.sh tour       run the scripted WiFi robot tour, save PNGs
#   ./sim/sim.sh video [f]  record the robot opening every menu page -> MP4
#   ./sim/sim.sh build      compile only
#   ./sim/sim.sh shell      interactive shell in the build container
#   ./sim/sim.sh clean      remove build output (keeps the Zephyr workspace)
#
# Environment overrides:
#   SIM_WS      Zephyr west workspace (default: ~/zephyr-pse84 if it exists,
#               else sim/workspace — created on demand)
#   SIM_IMAGE   Docker image tag (default: pse84-sim)
#   SIM_VIDEO_MAX  longest recording for video, in seconds (default: 150)
#   SIM_SCENARIO  scenario for window/vnc runs: "boot" (default) or "wifi"
#
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

SIM_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SIM_DIR/.." && pwd)"
FW="$REPO_ROOT/firmware"
IMAGE="${SIM_IMAGE:-pse84-sim}"
BUILD_DIR=builds/sim-app          # relative to the workspace
APP=/fw/app_sim

# Workspace: prefer an existing checkout, else keep it beside this script.
if [ -n "${SIM_WS:-}" ]; then
    WS="$SIM_WS"
elif [ -d "$HOME/zephyr-pse84/zephyr" ]; then
    WS="$HOME/zephyr-pse84"
else
    WS="$SIM_DIR/workspace"
fi

say()  { printf '\033[36m==\033[0m %s\n' "$*"; }
die()  { printf '\033[31m!!\033[0m %s\n' "$*" >&2; exit 1; }

# Docker Desktop puts its CLI in places that are not always on PATH — a login
# shell picks them up from a profile, but a non-interactive shell, a cron job or
# a CI step often does not, and the failure reads as "Docker not found" on a
# machine where Docker is plainly running. Resolve the binary ourselves instead
# of depending on the caller's environment.
DOCKER="${DOCKER:-}"
if [ -z "$DOCKER" ]; then
    for cand in docker \
                /usr/local/bin/docker \
                /opt/homebrew/bin/docker \
                /Applications/Docker.app/Contents/Resources/bin/docker \
                "$HOME/.docker/bin/docker" \
                /usr/bin/docker; do
        if command -v "$cand" >/dev/null 2>&1; then DOCKER="$(command -v "$cand")"; break; fi
        if [ -x "$cand" ]; then DOCKER="$cand"; break; fi
    done
fi

dock() { "$DOCKER" run --rm -v "$WS:/work" -v "$FW:/fw" -w /work "$@"; }

# --- environment -------------------------------------------------------------
need_docker() {
    [ -n "$DOCKER" ] || die "Docker CLI not found. Install Docker Desktop, or set DOCKER=/path/to/docker."
    "$DOCKER" info >/dev/null 2>&1 || die "Found $DOCKER but the daemon is not responding. Start Docker Desktop and retry."
}

ensure_image() {
    if ! "$DOCKER" image inspect "$IMAGE" >/dev/null 2>&1; then
        say "building $IMAGE image (one-time, a few minutes)"
        "$DOCKER" build -t "$IMAGE" "$SIM_DIR"
    fi
}

ensure_workspace() {
    if [ -d "$WS/zephyr" ]; then
        return
    fi
    say "fetching the Zephyr workspace into $WS (one-time, ~1 GB)"
    mkdir -p "$WS/manifest"
    rsync -a "$FW/west.yml" "$WS/manifest/west.yml"
    "$DOCKER" run --rm -v "$WS:/work" -w /work "$IMAGE" bash -c '
        set -e
        git config --global --add safe.directory "*"
        west init -l manifest
        west update --narrow -o=--depth=1'
    say "workspace ready"
}

prepare() { need_docker; ensure_image; ensure_workspace; }

build() {
    say "building app_sim (native_sim/native/64)"
    dock "$IMAGE" west build -d "$BUILD_DIR" -b native_sim/native/64 "$APP" \
        -- -DZEPHYR_EXTRA_MODULES=/fw -DZEPHYR_TOOLCHAIN_VARIANT=host
}

# --- commands ----------------------------------------------------------------
cmd_doctor() {
    printf 'repository : %s\n' "$REPO_ROOT"
    printf 'workspace  : %s%s\n' "$WS" \
        "$( [ -d "$WS/zephyr" ] && echo '  (ready)' || echo '  (will be fetched on first run)')"
    if [ -n "$DOCKER" ] && "$DOCKER" info >/dev/null 2>&1; then
        printf 'docker     : ok  (%s)  [%s]\n' \
            "$("$DOCKER" version --format '{{.Server.Os}}/{{.Server.Arch}}')" "$DOCKER"
    elif [ -n "$DOCKER" ]; then
        printf 'docker     : CLI at %s but the daemon is not responding <- start Docker Desktop\n' "$DOCKER"
    else
        printf 'docker     : CLI not found <- install Docker Desktop, or set DOCKER=/path/to/docker\n'
    fi
    [ -n "$DOCKER" ] && "$DOCKER" image inspect "$IMAGE" >/dev/null 2>&1 \
        && printf 'image      : %s present\n' "$IMAGE" \
        || printf 'image      : %s not built yet (sim.sh setup)\n' "$IMAGE"
    if [ "$(uname)" = "Darwin" ]; then
        [ -d /Applications/Utilities/XQuartz.app ] \
            && printf 'XQuartz    : installed — `sim.sh window` available\n' \
            || printf 'XQuartz    : not installed — use `sim.sh vnc` instead\n'
    fi
    printf '\nNext: ./sim/sim.sh setup   then   ./sim/sim.sh window\n'
}

# macOS: XQuartz must listen on TCP and admit the Docker VM's address, or SDL
# reports "x11 not available". Both are fixed here rather than in a README step.
ensure_xquartz() {
    if [ "$(defaults read org.xquartz.X11 nolisten_tcp 2>/dev/null)" != "0" ]; then
        say "enabling XQuartz network clients (one-time)"
        defaults write org.xquartz.X11 nolisten_tcp -bool false
        osascript -e 'quit app "XQuartz"' 2>/dev/null || true
        sleep 2
    fi
    if ! pgrep -x Xquartz >/dev/null 2>&1; then
        say "starting XQuartz"
        open -a XQuartz || die "XQuartz not installed — use: ./sim/sim.sh vnc"
        for _ in $(seq 1 15); do
            nc -z -G1 localhost 6000 2>/dev/null && break
            sleep 1
        done
    fi
    nc -z -G1 localhost 6000 2>/dev/null \
        || die "XQuartz is not accepting TCP on :6000 — quit it fully and retry, or use: ./sim/sim.sh vnc"
    # Containers reach the X server from the Docker VM's NAT address, not localhost.
    local gw
    gw="$("$DOCKER" run --rm "$IMAGE" getent hosts host.docker.internal 2>/dev/null | awk '{print $1}' | head -1)"
    DISPLAY=:0 xhost +localhost >/dev/null 2>&1 || true
    [ -n "$gw" ] && DISPLAY=:0 xhost + "$gw" >/dev/null 2>&1 || true
}

cmd_window() {
    prepare; build
    local disp="${DISPLAY:-}"
    if [ "$(uname)" = "Darwin" ]; then
        ensure_xquartz
        disp="host.docker.internal:0"
        say "using XQuartz at $disp"
    fi
    say "running — mouse = touch, Ctrl-C to quit"
    # XQuartz cannot serve GLX over TCP ("failed to create drisw screen"), so
    # keep SDL on its software renderer.
    dock -e DISPLAY="$disp" -e SDL_VIDEODRIVER=x11 \
         -e SDL_RENDER_DRIVER=software -e SDL_FRAMEBUFFER_ACCELERATION=0 \
         -e SIM_SCENARIO="${SIM_SCENARIO:-boot}" "$IMAGE" \
         "./$BUILD_DIR/zephyr/zephyr.exe"
}

cmd_vnc() {
    prepare; build
    say "VNC ready — connect to  vnc://localhost:5900"
    say "  macOS: Finder -> Go -> Connect to Server (Cmd-K) -> paste that URL"
    say "Ctrl-C here to stop."
    dock -p 5900:5900 -e SIM_SCENARIO="${SIM_SCENARIO:-boot}" \
         -e SDL_RENDER_DRIVER=software "$IMAGE" bash -c "
        Xvfb :99 -screen 0 900x560x24 >/dev/null 2>&1 &
        sleep 1
        x11vnc -display :99 -forever -nopw -quiet >/dev/null 2>&1 &
        DISPLAY=:99 SDL_VIDEODRIVER=x11 ./$BUILD_DIR/zephyr/zephyr.exe"
}

cmd_shot() {
    local out="${1:-sim_shot.png}"
    prepare; build
    say "headless capture (~12 s)"
    dock -e SIM_SCENARIO="${SIM_SCENARIO:-boot}" "$IMAGE" bash -c "
        Xvfb :99 -screen 0 900x560x24 >/dev/null 2>&1 &
        sleep 1
        export DISPLAY=:99 SDL_VIDEODRIVER=x11
        timeout 13 ./$BUILD_DIR/zephyr/zephyr.exe >/dev/null 2>&1 &
        sleep 10
        xwd -root -silent -out /tmp/s.xwd
        xwdtopnm /tmp/s.xwd 2>/dev/null | pnmtopng > '$BUILD_DIR/shot.png'"
    rsync -a "$WS/$BUILD_DIR/shot.png" "$out"
    say "saved: $out"
}

cmd_tour() {
    local outdir="${1:-$REPO_ROOT/screenshots/sim-harness}"
    prepare; build
    say "running the scripted WiFi robot tour (~18 s)"
    dock -e SIM_SCENARIO=wifi "$IMAGE" bash -c "
        Xvfb :99 -screen 0 900x560x24 >/dev/null 2>&1 &
        sleep 1
        export DISPLAY=:99 SDL_VIDEODRIVER=x11
        mkdir -p '$BUILD_DIR'
        timeout 18 ./$BUILD_DIR/zephyr/zephyr.exe 2>&1 | grep -E 'sim radio|snapshot' || true
        for f in $BUILD_DIR/tour_*.xwd; do
            [ -f \"\$f\" ] || continue
            xwdtopnm \"\$f\" 2>/dev/null | pnmtopng > \"\${f%.xwd}.png\"
        done"
    mkdir -p "$outdir"
    rsync -a "$WS/$BUILD_DIR"/tour_*.png "$outdir"/ 2>/dev/null || true
    say "screenshots in: $outdir"
    ls -1 "$outdir"/tour_*.png 2>/dev/null | sed 's/^/    /' || true
}

# Record the robot driving the UI. Frames are grabbed from the container's own X
# display until the scenario says that it is done, or for SIM_VIDEO_MAX seconds,
# then assembled on the host — ffmpeg is not in the image, and keeping it out
# keeps the image small.
cmd_video() {
    local out="${1:-sim_tour.mp4}" fps=10 max="${SIM_VIDEO_MAX:-150}"
    local countdown="${SIM_COUNTDOWN:-5}"
    prepare; build
    command -v ffmpeg >/dev/null 2>&1 \
        || die "ffmpeg not found on the host (brew install ffmpeg) — 'sim.sh tour' still works."
    say "recording the menu tour until it ends (about 80s, at most ${max}s)"
    say "a ${countdown}s countdown plays first, so a screen recorder can be started in time"
    dock -e SIM_SCENARIO=pages -e SIM_COUNTDOWN="$countdown" "$IMAGE" bash -c "
        rm -rf '$BUILD_DIR/frames'; mkdir -p '$BUILD_DIR/frames' '$BUILD_DIR'
        Xvfb :99 -screen 0 900x560x24 >/dev/null 2>&1 &
        sleep 1
        export DISPLAY=:99 SDL_VIDEODRIVER=x11 SDL_RENDER_DRIVER=software
        ./$BUILD_DIR/zephyr/zephyr.exe >/tmp/sim.log 2>&1 &
        APP=\$!
        n=0 last=-1 end=\$((SECONDS + $max))
        while [ \$n -ne \$last ]; do
            if [ \$last -lt 0 ]; then
                if grep -q 'sim_scenario: done' /tmp/sim.log; then
                    last=\$((n + $fps))      # one more second of the last page
                elif [ \$SECONDS -ge \$end ]; then
                    echo '!! the tour did not end within ${max}s: the video is cut off' >&2; break
                elif ! kill -0 \$APP 2>/dev/null; then
                    echo '!! the simulator stopped before the end of the tour' >&2; tail -5 /tmp/sim.log >&2; break
                fi
            fi
            xwd -root -silent -out '$BUILD_DIR/frames/f'\$(printf %04d \$n)'.xwd' 2>/dev/null
            n=\$((n + 1))
            sleep 0.$(printf %02d $((100 / fps)))
        done
        kill \$APP 2>/dev/null
        for f in $BUILD_DIR/frames/*.xwd; do
            xwdtopnm \"\$f\" 2>/dev/null | pnmtopng > \"\${f%.xwd}.png\" 2>/dev/null
            rm -f \"\$f\"
        done
        for f in $BUILD_DIR/pg_*.xwd; do
            [ -f \"\$f\" ] || continue
            xwdtopnm \"\$f\" 2>/dev/null | pnmtopng > \"\${f%.xwd}.png\"
        done"
    say "encoding $out"
    ffmpeg -y -loglevel error -framerate "$fps" \
        -pattern_type glob -i "$WS/$BUILD_DIR/frames/*.png" \
        -c:v libx264 -pix_fmt yuv420p -vf "scale=trunc(iw/2)*2:trunc(ih/2)*2" \
        "$out"
    local shots="$REPO_ROOT/screenshots/sim-harness"
    mkdir -p "$shots"
    rsync -a "$WS/$BUILD_DIR"/pg_*.png "$shots"/ 2>/dev/null || true
    say "video : $out"
    say "stills: $shots (pg_*.png)"
}

cmd_shell() { prepare; say "container shell (workspace at /work, firmware at /fw)"; dock -it "$IMAGE" bash; }

cmd_clean() {
    rm -rf "${WS:?}/$BUILD_DIR"
    say "removed $WS/$BUILD_DIR (Zephyr workspace kept)"
}

case "${1:-window}" in
doctor) cmd_doctor ;;
setup)  prepare; say "setup complete — run: ./sim/sim.sh window" ;;
build)  prepare; build ;;
window) cmd_window ;;
vnc)    cmd_vnc ;;
shot)   shift || true; cmd_shot "${1:-}" ;;
tour)   shift || true; cmd_tour "${1:-}" ;;
video)  shift || true; cmd_video "${1:-}" ;;
shell)  cmd_shell ;;
clean)  cmd_clean ;;
-h|--help|help) sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//' ;;
*) die "unknown command: $1  (try: ./sim/sim.sh help)" ;;
esac
