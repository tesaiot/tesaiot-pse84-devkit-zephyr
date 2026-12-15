# fps_probe - measuring UI frame rate on BENTO CM55 (note)

No dedicated probe script yet; two zero-hardware options are available
tonight and one follows from the VG-Lite port:

1. **LVGL built-in perf monitor** (fastest): add to the CM55 display
   build `CONFIG_LV_USE_PERF_MONITOR=y`. LVGL overlays FPS + CPU% on the
   bottom-right of the panel. No serial parsing needed; read it off the
   screen or a photo.

2. **Serial timestamp probe**: have the display loop log a line every N
   frames (e.g. `fps: <value>` each second from `lv_timer_handler`
   cadence). Then reuse `serial_smoke.py`'s port discovery
   (`find_candidate_ports()`) and compute frames/second from timestamp
   deltas - a `fps_probe.py` becomes a ~30-line variant of
   `serial_smoke.py` once the display driver lands its render loop and
   log format. Keep 115200 baud; one line per second is negligible load.

3. **VG-Lite counters** (after T2.1 runtime bring-up): `vg_lite_finish()`
   completion timestamps around each frame give pure-GPU frame time,
   separating GPU cost from LVGL software cost. Combine with (2).

Target from SPEC: 33 ms refresh (30 fps) with `LV_DISPLAY_RENDER_MODE_FULL`
double buffering; heavy pages (spectrum) are only expected to hold
30 fps with the VG-Lite backend enabled.
