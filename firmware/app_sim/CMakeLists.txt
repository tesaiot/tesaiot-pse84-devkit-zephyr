# BENTO UI simulation harness — the portable UI layer (modules/bento_ui +
# assets + thai_text) running on Zephyr's native_sim with an SDL window.
#
# Purpose: iterate on the UI in seconds on the dev host instead of the
# ~15-minute build+flash+debug cycle on silicon. Drivers, the secure image and
# the multicore architecture stay on real hardware; this target compiles NONE
# of them — the same devicetree gating that keeps the bare kit byte-identical
# (no tesa,qwa309 marker => hardware pages compile out) makes this build work
# with zero stubs.
#
# Linux-only (Zephyr POSIX arch); on macOS build inside the container from
# scripts/docker/Dockerfile.sim via scripts/run_sim.sh.
#
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_app_sim)

target_sources(app PRIVATE
  src/main.c
  src/sim_feed.c
  src/sim_io.c
  src/sim_scenario.c
  src/snapshot.c
)
