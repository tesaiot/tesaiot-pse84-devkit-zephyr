# 005 IMU Motion Monitor

This standalone CM55 application reads the onboard BMI270. It reports
acceleration in m/s^2 and angular velocity in rad/s to three decimal places
alongside the integer micro-unit fields and raw register readings.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/005_IMU_Motion_Monitor"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-005 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-005 --domain enable_cm55 --no-rebuild
west flash -d builds/example-005 --domain 005_IMU_Motion_Monitor --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After reset, wait for the startup command list,
then start a fresh capture and send the following commands in order. Wait for
each command's full response before sending the next.

```text
info
imu configure
imu read
bmi raw
invalid
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks the 100 Hz setup, BMI270 chip ID and raw vectors,
readable values against their integer fields, and acceleration plausibility
with the board at rest. Keep the board stationary during capture.

Source: PSOC_E84_Playground chapter 005, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
