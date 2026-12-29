# 027 Storage Resilience and Factory Reset

This example exercises the authenticated filesystem lifecycle in a dedicated
1 MiB partition at external flash offset `0x01d00000`. It uses a dedicated
PSA key, nonce counter, and protected reset journal.

## Build and flash

Activate the Python environment for your Zephyr west workspace. From the
repository root, record the example path and enter the workspace.

```bash
example_dir="$PWD/examples/027_Storage_Resilience_Factory_Reset"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-027 -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
  "$example_dir" -- "-DOPENOCD=$openocd"
west flash -d builds/example-027 --no-rebuild
```

The app-local QSPI compatibility shim targets Zephyr 4.5.0-rc1-231. The firmware
was built with that revision. The flash runner programs the app and its
matching TF-M image.

## Verify a saved UART log

The live factory-reset command erases the dedicated partition and replaces its
key and counter. Only run it on disposable example data. The log verifier
reads a `serial.log` captured at 115200 baud by the original Playground
acceptance driver.

```bash
python3 "$example_dir/test_firmware.py" /path/to/serial.log
```

The verifier checks confirmation handling, generation advancement, readback,
rejection of old ciphertext after reset, and persistence after reboot.
This test does not simulate physical power loss during reset.
