# 011 Bluetooth LE Advertiser

This standalone CM55 application advertises as `PSE84-Playground` and
exposes the Nordic UART Service (NUS) with loopback enabled.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/011_Bluetooth_LE_Advertiser"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-011 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-011 --domain enable_cm55 --no-rebuild
west flash -d builds/example-011 --domain 011_Bluetooth_LE_Advertiser --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After reset, wait for the startup command list,
then start a fresh capture and send the following commands in order. Wait for
each command's full response before sending the next.

```text
info
bt status
bt advertise stop
bt advertise start
help
invalid
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier covers the UART advertising controls and reported NUS settings.
Over-the-air discovery and NUS data exchange require a BLE central.

Source: PSOC_E84_Playground chapter 011, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
