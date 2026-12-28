# 015 Device Settings CRC

This standalone CM55 application stores device settings using Zephyr Settings
and its Flash Circular Buffer backend with entry CRC enabled.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/015_Device_Settings_CRC"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-015 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-015 --domain enable_cm55 --no-rebuild
west flash -d builds/example-015 --domain 015_Device_Settings_CRC --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After startup, begin a fresh capture.
The factory reset erases the shared 1 MiB scratch partition at external
flash offset zero, including any chapter 014 filesystem. Use disposable data.
Wait for `OK READY=1` after factory reset and after reboot.

```text
settings info
settings factory-reset
settings set interval_ms 1500
settings set enabled 1
settings set name E84-CRC
settings reboot
settings show
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The log verifier checks backend configuration, successful setting writes,
and the values restored after reboot. It does not inject damaged records.

Source: PSOC_E84_Playground chapter 015, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
