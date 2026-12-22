# 004 Environment Monitor

This standalone CM55 application reports temperature and relative humidity
from the SHT40 and temperature and pressure from the DPS368. Values use
millionths of degrees Celsius, percent relative humidity, or kilopascals.
Each reading also appears with two decimal places and a unit for terminal use.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/004_Environment_Monitor"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-004 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-004 --domain enable_cm55 --no-rebuild
west flash -d builds/example-004 --domain 004_Environment_Monitor --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After reset, wait for the startup command list,
then start a fresh capture and send the following commands in order. Wait for
each command's full response before sending the next.

```text
info
help
invalid
env read
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks command responses, all four integer readings, and the
read success marker. Calibration and measurement accuracy are outside this check.

Source: PSOC_E84_Playground chapter 004, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
