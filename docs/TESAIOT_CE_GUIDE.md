# Zephyr on the TESAIoT Dev Kit: send sensor values to your TESAIoT Community Edition, encrypted

[ภาษาไทย](TESAIOT_CE_GUIDE.th.md)

> Developer Preview. Use test data only. Technical details: [MQTT_TLS.md](../firmware/docs/MQTT_TLS.md)

## What you get

The board reads its sensors and sends them to your own TESAIoT Community Edition (CE) over MQTT with TLS, port 8884. It signs in with the device id and a password, and it checks the server's certificate before it sends anything.

## What you need

- A TESAIoT Dev Kit and its USB cable
- A Wi-Fi network that reaches your CE server and the internet (the board gets the time from NTP)
- Your own TESAIoT CE server ([tesaiot-community-edition](https://github.com/tesaiot/tesaiot-community-edition))
- A computer with Linux or macOS, Git, Python 3.12 or newer, about 10 GB of free space, CMake, Ninja and dtc (on Ubuntu 24.04 also `python3-dev`), and the Zephyr SDK
- ModusToolbox Programming Tools, to flash the board
- A serial terminal

## Part 1: prepare the server (once)

The steps and names below are from the CE documentation.

1. The server certificate must contain the name or address that the board will use. On an installed server set it once: `make set-domain DOMAIN=<name or IP>`, then `make init-pki`. Read the CE README before you run this on a server that is already in use.
2. In CE open **Devices → Add Device**, choose server TLS (password), and save. Note the **Device ID**.
3. Set the device's password with **Reset Password**.
4. Download the device's Server-TLS bundle and keep `ca-root.pem`. It is a public certificate, not a secret. The password is a secret.

## Part 2: build and flash

Flashing replaces the firmware on the board. Keep what you need to restore it.

1. Set up the workspace as the [Quick start](../README.md#quick-start) says.
2. Build: `firmware/scripts/build_tesaiot.sh --ce-mqtt`
   - To build the certificate in, put the path of `ca-root.pem` after `--ce-mqtt`.
3. Flash all three images: `firmware/scripts/flash_all.sh --ce-mqtt`

For the bare kit, give `--kit` to **both** commands, build and flash.

Without `--ce-mqtt` the firmware is the same as before.

## Part 3: connect

Open the KitProg3 serial port at 115200 baud.

| Step | Do | You should see |
|---|---|---|
| 1 | Start the board | The display comes up and the log shows `random numbers ready` |
| 2 | `bento ce random` | PASS |
| 3 | Join Wi-Fi from the board's display | The display shows that Wi-Fi is connected |
| 4 | `bento ce status` | `no login`, and sensible sensor values |
| 5 | `bento ce ca`, then paste the whole of `ca-root.pem`, including the BEGIN and END lines (skip if you built it in). The paste ends by itself at the END CERTIFICATE line; you press no key. Ctrl-C cancels | `paste ca-root.pem, one certificate; Ctrl-C cancels:` and, after the paste, `CA certificate set (<n> characters)` |
| 6 | `bento ce login <host> <device-id>`, then type the password when asked and press Enter. What you type is not shown. Ctrl-C cancels | `login set, see: bento ce status` |
| 7 | `bento ce status` | `connected`, and the count of confirmed messages rises |
| 8 | In CE open the device and its **Telemetry** tab | The values match those on the board |

`<host>` must be a name or address that is in the server certificate.

`bento ce logout` signs the board out. To change the certificate, log out first.

If step 5 does not take the certificate:

| The shell says | What to do |
|---|---|
| `not accepted: longer than <max> characters` | Paste one certificate only, `ca-root.pem` |
| `not accepted: characters are missing, paste it again` | Paste it again |
| `not accepted` | Check that you pasted the whole of `ca-root.pem` |
| `cancelled, no CA certificate is set` | You pressed Ctrl-C; start again |
| `a login is set: bento ce logout first` | Run `bento ce logout`, then `bento ce ca` |

## What is sent

Topic `device/<device-id>/telemetry`, QoS 1.

| Value | Meaning |
|---|---|
| temperature | °C, from the SHT4x sensor |
| humidity | %, from the SHT4x sensor |
| pressure | hPa, from the DPS368 sensor |
| uptime_s | seconds since the board started |
| sent | message counter |

A message is sent every 30 seconds. The build setting `CONFIG_BENTO_CE_MQTT_INTERVAL_SEC` changes this, from 1 to 3600 seconds. A sensor that has been silent for 10 seconds is left out of the message. No value is made up.

## If it does not connect

| `bento ce status` says | Meaning | What to do |
|---|---|---|
| no CA certificate | None pasted or built in | Step 5 |
| no network | Wi-Fi is not connected | Join Wi-Fi from the board's display |
| clock not set | No answer from NTP yet | Check that the network reaches the internet, and wait |
| no random numbers, TLS refused | The CM55 image lacks `seed.conf`, or its random generator fails | Build and flash all three images again with `--ce-mqtt` |
| waiting to retry, last error -113 | The certificate check failed: wrong issuer, name or dates | Use the `ca-root.pem` of this server and a host name that is in its certificate |
| waiting to retry, last error -118 | The host name was not found | Check the name, or use the address |
| device id or password refused | The server refused the sign-in. The board stops trying | Check them and log in again |

Between attempts the board waits 5 seconds, then longer each time, up to 60 seconds.

## Security: what to know

- The issuer, the name and the dates of the server certificate are always checked. This cannot be turned off.
- The password is kept in memory only and is never printed. After a reset you must enter the password again, and paste the certificate again if you did not build it in.
- The time comes from plain NTP, which is not authenticated.

## What has been proven, and what has not

**On a board** (one short run, TESAIoT Dev Kit, 28 December 2026): four messages were confirmed; with another CA the connection was refused (error -113); with the right CA it connected again.

**Only on a computer** (`native_sim`), not recorded on a board: a wrong password is refused; a wrong host name is refused; TLS is refused without random numbers; and the connection comes back after the network path to the server was cut and restored.

## Not yet covered

- The Eva Kit has not been tried. The bare kit (`--kit`) has not been tried with `--ce-mqtt` on a board.
- On a board no result is recorded for: `bento ce random`, a wrong password, a wrong host name, what happens after a reset, and one hour connected.
- Recovery with a real access point has not been tried.
