# 009 PDM Microphone

This standalone CM55 app uses the kit's onboard PDM microphones and Zephyr's
DMIC driver. It captures eight 100 ms buffers in mono, then eight in stereo,
at 16 kHz and 16-bit PCM. UART reports buffer sizes and indices.

## Build and flash

Activate your Zephyr west workspace's Python environment. From the repository
root, record the example path and enter the workspace.

```bash
example_dir="$PWD/examples/009_PDM_Microphone"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-009 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd"
west flash -d builds/example-009 --domain enable_cm55 --no-rebuild
west flash -d builds/example-009 --domain 009_PDM_Microphone --no-rebuild
```

## Verify the UART log

Start capturing at 115200 baud, 8N1, before resetting the board. The sample
runs once and prints `Exiting`. Save the UART log and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The test checks driver delivery of 16 PCM buffers and the reported mode and
size of each buffer. Acoustic response and physical channel identity require
separate tests.

Source: Zephyr `samples/drivers/audio/dmic` at revision `74b7173e9c92`, with
the PSoC Edge E84 AI Kit overlay applied as this application's default.
