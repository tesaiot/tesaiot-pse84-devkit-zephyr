# 013 External Flash Raw Access

This standalone CM55 application writes and reads a deterministic 256-byte
pattern in the first sector of the board’s external QSPI scratch partition.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/013_External_Flash_Raw_Access"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-013 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-013 --domain enable_cm55 --no-rebuild
west flash -d builds/example-013 --domain 013_External_Flash_Raw_Access --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After reset, wait for the startup command list,
then start a fresh capture and send the following commands in order. Wait for
each command's full response before sending the next.

```text
flash info
help
flash write
flash read
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The write command checks the entire first 256 KiB sector before erasing.
It accepts a blank sector or the exact pattern left by an earlier run.
A successful test leaves the pattern in scratch flash. The verifier checks
the geometry and the expected CRC for both the write and the readback.

Source: PSOC_E84_Playground chapter 013, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
