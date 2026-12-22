# 002 LED Blink Serial Control

This standalone CM55 application controls the kit's LED0 through the KitProg3
UART. It boots with blinking enabled and a 500 ms interval between toggles.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/002_LED_Blink_Serial_Control"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-002 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-002 --domain enable_cm55 --no-rebuild
west flash -d builds/example-002 --domain 002_LED_Blink_Serial_Control --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

After reset and boot, start a fresh capture at 115200 baud, 8N1. Send these
commands in order, waiting for each response:

```text
info
help
led blink period 10
led blink period 250
led blink stop
led blink start
led blink period 500
led blink status
```

Save the command-session output as `uart.log` and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The tester checks the eight recorded responses and their order. Visually check
LED0 if physical blink behavior matters for your test.

Source: PSOC_E84_Playground chapter 002, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
