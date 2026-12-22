# 010 Wi-Fi SSID Scan

This standalone CM55 application scans nearby Wi-Fi networks with the kit's
CYW55513 radio and reports SSIDs, signal strength, and channels over UART.
The scan requires no network credentials.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/010_WiFi_SSID_Scan"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-010 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-010 --domain enable_cm55 --no-rebuild
west flash -d builds/example-010 --domain 010_WiFi_SSID_Scan --no-rebuild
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
wifi scan
wifi status
```

Wait for the scan completion line before sending `wifi status`. Save the
command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks scan completion and matches the result count against the
UART records and final status. A scan can succeed with zero networks. Treat
captures containing nearby network names as local test data.

Source: PSOC_E84_Playground chapter 010, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
