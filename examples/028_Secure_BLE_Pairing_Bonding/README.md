# 028 Secure BLE Pairing and Bonding

The CM55 app uses LE Secure Connections Just Works and stores bonds in its
dedicated ZMS partition at external flash offset `0x01f00000`. NUS receive
and notification subscription require an encrypted link. Just Works
provides encryption without MITM authentication.

## Build and flash

Activate the Python environment for your Zephyr west workspace. From the
repository root, record the example path and enter the workspace.

```bash
example_dir="$PWD/examples/028_Secure_BLE_Pairing_Bonding"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-028 -b kit_pse84_ai/pse846gps2dbzc4a/m55 --sysbuild \
  "$example_dir" -- "-DOPENOCD=$openocd"
west flash -d builds/example-028 --no-rebuild
```

## Verify saved UART logs

Use a Linux BLE central to run the Playground host acceptance test for
`PSE84-Secure-BLE`. Capture UART at 115200 baud, 8N1. Include the console
commands `info`, `bt bonds`, `bt bond clear WRONG`, `help`, and `invalid`
in the first capture. The host test sends `secure-bond-test` and
`bonded-reconnect`.

Reset the board and start a second capture. Request `info` before reconnecting.
Reconnect with the retained host bond without requesting pairing and send
`after-board-reboot` through NUS. Verify the echoed data on the host.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart-before-reset.log /path/to/uart-after-reset.log
```

The log verifier checks the reported encryption level, both sides of the NUS
loopback, and a restored bond with no new pairing after reset.

Source: PSOC_E84_Playground chapter 028 with its board-tested Bluetooth RX
stack configuration.
