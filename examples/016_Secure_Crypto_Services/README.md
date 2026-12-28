# 016 Secure Crypto Services

This standalone CM33 non-secure application exercises TF-M PSA Crypto.
It checks AES-128-GCM encryption and decryption, P-256 ECDH agreement,
P-256 ECDSA signing and verification, and rejection of modified test inputs.
The UART prints operation outcomes.

## Build and flash

From the repository root, record the app path and enter your Zephyr west
workspace with its Python environment active.

```bash
example_dir="$PWD/examples/016_Secure_Crypto_Services"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-016 -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
  "$example_dir" -- "-DOPENOCD=$openocd"
west flash -d builds/example-016 --no-rebuild
```

Use the Infineon OpenOCD path for your installation. The flash runner programs
the application with its matching TF-M image.

## Verify the UART log

Capture UART at 115200 baud, 8N1, starting before reset. Wait for `OK READY=1`.
Send these commands in order, waiting for each response before proceeding.

```text
crypto info
crypto aes
crypto ecdh
crypto ecdsa
crypto all
```

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The AES key and nonce are fixed public test values. Use them only for this
example. This test covers PSA API behavior with TF-M development firmware.

Source: PSOC_E84_Playground chapter 016, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
