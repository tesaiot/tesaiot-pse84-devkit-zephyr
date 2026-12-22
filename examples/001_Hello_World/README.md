# 001 Hello World

This standalone CM55 application prints a greeting on the PSoC Edge E84 AI
Kit's KitProg3 UART two seconds after boot.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/001_Hello_World"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-001 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-001 --domain enable_cm55 --no-rebuild
west flash -d builds/example-001 --domain 001_Hello_World --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware. Open a UART capture at 115200 baud, 8N1, then reset
the board and save the captured text.

## Verify the UART log

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier expects a complete line containing
`Hello from the PSOC Edge84 Zephyr playground!`.

Source: PSOC_E84_Playground chapter 001, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
