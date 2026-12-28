# 014 LittleFS Storage

This standalone CM55 application provides a LittleFS text-file console.
Mounting at boot disables automatic formatting. Use the explicit format
command to initialize disposable scratch storage.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/014_LittleFS_Storage"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-014 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-014 --domain enable_cm55 --no-rebuild
west flash -d builds/example-014 --domain 014_LittleFS_Storage --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After startup, begin a fresh capture.
The first command formats the shared 1 MiB scratch partition at external
flash offset zero and replaces any previous filesystem or settings there.
Run it only on disposable data. Wait for each response before sending the
next command, and wait for `OK MOUNT=0` after reboot.

```text
fs format
fs mkdir /lfs/test
fs create /lfs/test/value.txt
fs write /lfs/test/value.txt hello-littlefs
fs reboot
fs read /lfs/test/value.txt
fs ls
fs delete /lfs/test/value.txt
fs rmdir /lfs/test
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks format, file creation, write, reboot and remount,
readback, listing, and cleanup. Reboot persistence is tested at the
application level.

Source: PSOC_E84_Playground chapter 014, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
