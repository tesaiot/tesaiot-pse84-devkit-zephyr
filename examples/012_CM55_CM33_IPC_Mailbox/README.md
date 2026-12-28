# 012 CM55 to CM33-NS PSA Mailbox Relay

The CM33 non-secure application boots CM55 and provides the TF-M relay.
The CM55 application sends 100 synchronous PSA framework version requests.

## Build and flash

Activate the Python environment for your Zephyr west workspace. From the
repository root, record the example path and then change to the workspace.

```bash
example_dir="$PWD/examples/012_CM55_CM33_IPC_Mailbox"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-012-cm33 -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
  "$example_dir/cm33_ns" -- "-DOPENOCD=$openocd"
west build -d builds/example-012-cm55 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  "$example_dir/cm55" -- "-DPSE84_CM33_BUILD_DIR=$PWD/builds/example-012-cm33" "-DOPENOCD=$openocd"
west flash -d builds/example-012-cm55 --no-rebuild
west flash -d builds/example-012-cm33 --no-rebuild
```

Build CM33-NS first because CM55 consumes its generated TF-M headers. Flash
CM55 first because CM33-NS starts it. Use the Infineon OpenOCD path for your
installation.

## Verify the UART log

Capture UART at 115200 baud, 8N1, starting before reset. Wait for the CM33-NS
relay host and CM55 relay client markers. Send `ipc status` and wait for the
idle response, then send `ipc start` and wait for the final pass marker.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks the boot markers and all 100 ordered responses against a
stable, nonzero PSA version. Only start the relay with both cores running
because the CM55 client waits for replies without a timeout.

Source: PSOC_E84_Playground chapter 012, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
