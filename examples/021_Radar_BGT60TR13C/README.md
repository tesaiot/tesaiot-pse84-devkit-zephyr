# 021 BGT60TR13C Radar

This standalone CM55 example exercises the onboard Infineon radar over SCB3
SPI, keeping the chapter 017 CM33 startup module. The vendor driver keeps its
Apache-2.0 license and provenance.

## Build and flash

From the repository root,
record the example path and enter your Zephyr west workspace with its Python
environment active.

```bash
example_dir="$PWD/examples/021_Radar_BGT60TR13C"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-021 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd" \
  "-Denable_cm55_EXTRA_ZEPHYR_MODULES=$example_dir/../017_LVGL_Waveshare_4_3_Display/cm33_secure"
west flash -d builds/example-021 --no-rebuild
```

## Verify the UART log

At 115200 baud, 8N1, prefix each command below with `radar` and append a
unique eight-digit hexadecimal token. Record the command in the transcript,
for example `--> radar selftest 64 01234567`. Wait for each final response
before sending the next command.

```text
id
selftest 64
selftest 1
capture 16
capture 16
reset
selftest 4
capture 0
capture 65
capture -1
capture abc
capture 1junk
unknown
info
```

After that `info` response, send a line of 160 `x` characters, wait for
`FAIL RADAR COMMAND_TOO_LONG`, then send one final tokenized `radar info`.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks chip ID, data-ready status, every sample in the
deterministic FIFO self-test, frame statistics, and the CRC over little-endian
sample words. It also checks that two ADC captures differ and that the command
parser remains responsive. The example reports raw ADC acquisition.

Source: PSOC_E84_Playground chapter 021, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
