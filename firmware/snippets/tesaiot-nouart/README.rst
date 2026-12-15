.. _snippet-tesaiot-nouart:

TESAIoT UART-less UI snippet (tesaiot-nouart)
#############################################

.. code-block:: console

   west build -S tesaiot-nouart [...]

Overview
********

Selects the CM55 configuration used by the 3-image TESAIoT product: the LVGL
panel image with a cooperative touch driver and no serial console.

Two things are bundled, because on this SoC they are not independent choices:

* **Cooperative touch.** The FT5406 controller is polled from the LVGL indev
  read callback instead of through the Zephyr input subsystem, whose dispatch
  thread faults on this CM55. The ``focaltech,ft5336`` devicetree node stays in
  place — the cooperative driver reads its bus, address and orientation — so
  the in-tree driver has to be switched off explicitly.

* **No UART console.** ``uart2`` is disabled and the ``zephyr,console`` /
  ``zephyr,shell-uart`` choices are dropped. SCB2 belongs to the CM33
  non-secure image; if the CM55 also drives it, the CM55 takes an unexpected
  SCB2 interrupt and halts with the panel blank. Logging stays compiled in,
  only its UART backend is removed.

The snippet also enables the CM33→CM55 IPC receive path, which is what feeds
the Wi-Fi Connect page and the top-bar clock.

Requirements
************

A CM55 target on ``kit_pse84_ai`` built against this module. Standalone
two-image builds that keep their own console must not use this snippet.

Programming
***********

.. code-block:: console

   west build -p always -b kit_pse84_ai/pse846gps2dbzc4a/m55 --sysbuild \
     -S tesaiot-nouart <module>/app_cm55 -- -DZEPHYR_EXTRA_MODULES=<module>
