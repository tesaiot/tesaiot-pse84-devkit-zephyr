# 022 Radar AI Gestures

Ports the actual DEEPCRAFT model and preprocessing from the local
`Temp/Radar` example to the TESA AIoT E84. Live BGT60TR13C radar samples feed
TensorFlow Lite Micro on CM55 and produce `unlabelled`, `Circle`, and `Push`
scores. This is **UART-only**, like the reference application: no radar LCD UI,
range/velocity output, presence guarantee, or NPU acceleration is claimed.

Hardware acquisition and inference numerics have been tested. Human gesture
accuracy remains a manual acceptance test; a valid score is not proof that
the gesture label is correct.

## Model and acquisition

- Model ID: `850a926a-3fd3-4acd-9280-478d7a438955`.
- Original 77,360-byte float32 model, unchanged weights and class order.
- Original 128-point FFT, imaginary-component selection, and ten-frame
  windowing. Do not substitute FFT magnitude or normalize ADC values.
- One RX channel, 128 unsigned 12-bit samples per chirp, one chirp/frame,
  nominal 5.00407 ms/frame (~200 Hz), same P0 settings as `Temp/Radar`.
- Continuous FIFO acquisition across windows, with a prediction every ten
  frames (~20 Hz). The FIFO buffers incoming frames during inference and UART
  output. Unlike the reference, this port does not stop the radar for inference.
- Float32 inference runs on the **CM55 CPU**, not the U55 NPU. The supplied
  Cortex-M55 runtime archive is in its vendor `COMPONENT_U55` directory, but
  this model uses ordinary CPU Conv2D/FC/Mean/Reshape/Softmax/LSTM operators.
- Arena capacity 16,384 bytes; runtime reports 8,240 bytes used.
- Model state resets on each new run. Recurrent state is retained between
  windows within that run, as in the reference pipeline.

The chapter-local SCB3 PDL port is derived from Example 021. Wiring: MISO P21.4,
MOSI P21.5, SCLK P21.6, manual CS P21.7, reset P20.7, polled IRQ P20.3.
SPI is 6.25 MHz; register transfers are 8-bit, FIFO transfers 12-bit. This is
not a generic Zephyr sensor driver. Example 017 supplies secure-core clock
startup, and Example 021 supplies the Apache-2.0 portable sensor driver.

SPI transfers have a 20 ms deadline and each window read has a 2 s deadline.
FIFO overflow/underflow, clock or burst errors stop the run. SPI failures use
hardware reset to stop RF and invalidate the sensor until `ai reset` succeeds.
Inference errors are propagated, not converted to stale predictions.

## Local dependencies / licensing

The original model is covered by the reference project's Infineon license.
It is **not copied into this repository**. `prepare_model.py` checks SHA-256
of the locally installed model sources, then creates a runtime-adapted copy
and `.tflite` file only inside the Git-ignored build directory. Original
copyright notices are retained. Review the licenses in the dependency folders
before sharing source, model, libraries, or firmware.

Defaults relative to this folder:

```text
../../../Temp/Radar/proj_cm55/model/model.c
../../../Temp/Radar/proj_cm55/model/model.h
../../../Temp/mtb_shared/ml-tflite-micro/release-v3.4.0/
```

Install the reference and its dependencies through ModusToolbox Library Manager
if absent. The TFLM archive is hash-pinned; its revision is
`424235ab9eb882e21cd1958ab0594e58ed0f218b`. Matching headers must accompany it.
No global Zephyr files or files in `Temp` are modified.

The adaptation replaces only the ModusToolbox runtime binding and section
placement, makes weights read-only, and checks inference return codes. The
generated FFT arithmetic is unchanged. The C++ boundary uses the supplied
archive's short-enum ABI; the Zephyr application keeps its normal ABI.

## Build and flash

From the repository root, record the example path and enter your Zephyr west
workspace with its Python environment active.

```bash
example_dir="$PWD/examples/022_Radar_AI_Gestures"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-022 -b kit_pse84_ai/pse846gps2dbzc4a/m55   --sysbuild "$example_dir" -- "-DOPENOCD=$openocd"   "-Denable_cm55_EXTRA_ZEPHYR_MODULES=$example_dir/../017_LVGL_Waveshare_4_3_Display/cm33_secure"
west flash -d builds/example-022 --no-rebuild
```

For other dependency locations, append CMake overrides
`-DRADAR_REFERENCE_ROOT=/path/to/Radar` and
`-DMTB_TFLM_ROOT=/path/to/ml-tflite-micro/release-v3.4.0` to the build command.

## Verify a saved UART log

Use the original Playground chapter's serial driver to capture the full
`--case all` test at 115200 baud. Its log records the sent commands with
a `> ` prefix alongside the board responses.

```bash
python3 "$example_dir/test_firmware.py" /path/to/radar-ai.log
```

Pass `--windows N` if the capture used a different continuous window count.
The verifier checks deterministic inference, ADC CRCs, prediction order, score
consistency, control, parser rejection, and reset. The optional desktop
oracle in the serial driver additionally requires a local model and the
packages in `requirements-test.txt`.

Source: PSOC_E84_Playground chapter 022, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
