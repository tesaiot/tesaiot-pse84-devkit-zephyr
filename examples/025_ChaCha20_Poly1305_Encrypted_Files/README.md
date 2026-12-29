# 025 ChaCha20-Poly1305 Encrypted Files

The CM33 non-secure app uses TF-M PSA Crypto to protect binary records stored
in LittleFS. This example owns a dedicated 1 MiB partition at external flash
offset `0x00f00000`. Keys and nonce counters use TF-M persistent storage.

## Build and flash

Activate the Python environment for your Zephyr west workspace. From the
repository root, record the example path and enter the workspace.

```bash
example_dir="$PWD/examples/025_ChaCha20_Poly1305_Encrypted_Files"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-025 -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
  "$example_dir" -- "-DOPENOCD=$openocd"
west flash -d builds/example-025 --no-rebuild
```

The app-local QSPI compatibility shim targets Zephyr 4.5.0-rc1-231. The firmware
was built with that revision. The flash runner programs the app and its
matching TF-M image.

## Verify a saved UART log

Capture the original Playground chapter's acceptance run at 115200 baud, 8N1.
It records commands prefixed with `> ` in `serial.log`. The original driver
accepts `--init-blank` to initialize a completely erased partition. The
firmware refuses that operation if it finds existing data. The driver uses a
unique test filename and deletes it after the run.

```bash
python3 "$example_dir/test_firmware.py" /path/to/serial.log
```

The verifier checks the public ChaCha20-Poly1305 known-answer vector, file round
trips, nonce progression, authentication rejection, and persistence through
reboot and interrupted writes. The interruption checks use software resets.

Source: PSOC_E84_Playground chapter 025 and its committed shared encrypted-file
implementation.
