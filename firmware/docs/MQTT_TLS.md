# MQTT over TLS to TESAIoT Community Edition

The CM33 non-secure image can publish telemetry to a TESAIoT CE server on
port 8884. The server proves itself with its certificate; the device logs in
with its device id and password. The feature is opt-in (`mqtt.conf`); without
it the image does not change.

## Build

Take the server's **public** root certificate, `ca-root.pem`:

```bash
firmware/scripts/build_tesaiot.sh --ce-mqtt /path/to/ca-root.pem
```

Add `--kit` for the bare kit. This adds `mqtt.conf` to the radio image and
`seed.conf` to the CM55 image. Both are needed.

## Use

On the shell of the radio image, after Wi-Fi is connected:

```text
bento ce login <host> <device-id>     asks for the password, does not show it
bento ce status
bento ce logout
```

`<host>` must be a name or address that the server certificate contains.
Messages go to `device/<device-id>/telemetry` with QoS 1, every
`CONFIG_BENTO_CE_MQTT_INTERVAL_SEC` seconds.

| Status | Meaning |
|---|---|
| no CA certificate | the image was built without `CONFIG_BENTO_CE_CA_FILE` |
| clock not set | no NTP answer yet; certificate dates cannot be checked |
| no random numbers, TLS refused | no accepted seed from the CM55: its image lacks `seed.conf`, or its TRNG fails |
| waiting to retry, error -103 | TLS ended: wrong issuer, name or dates |
| device id or password refused | stops until the next login |

## Rules the code keeps

- The certificate's issuer, name and dates are always checked. There is no
  option that turns this off.
- The password is typed at run time, kept in RAM only and never printed. After
  a reset it must be typed again.
- TLS runs on real random numbers or not at all, see below.
- The clock comes from plain NTP, which is not authenticated.

## Random numbers

The CM33 non-secure image cannot reach the hardware random generator, so it asks
the CM55 for seeds over `bento_ipc` (`seed_entropy.c`, `seed_reply.c`).

- Two different seeds of 32 bytes are needed before the first random number.
- A seed is refused when all its bytes are equal or when it repeats the one
  before it. An answer that does not match the open request is ignored.
- Without them the entropy device returns an error. There is no default seed.
- Seeds are never logged, and are erased from shared memory once read.
- A seed that repeats after a reset cannot be noticed: nothing is stored.

## Test

`tests/ce_mqtt` runs the same source on native_sim against a CE **test**
server; `run.sh` lists the variables it needs. It checks that messages are
confirmed, and that a certificate that is expired, not yet valid, for another
name or from another issuer, a wrong password, an unset clock, a missing CA file
and a TRNG that fails, gives zeros or repeats itself all end without a delivered
message.

`tests/ipc_seed` checks the seed rules. Both tests compile the real ring and
CM55 code; only the TRNG is a stand-in.

`tests/ce_mqtt/run_long.sh` keeps a session open on Zephyr's own IP stack (TAP)
and can break the path in between. A lost session comes back by itself; the
pause between attempts grows from 5 to 60 seconds, so it can take a minute after
the server or network is back.

`tests/ce_shell` types the login into the real shell over an emulated UART and
checks that neither the screen nor the history shows the password, also when the
command and the password are pasted together.

## Trying it on a board

None of this has run on a board. Go in this order and stop at the first step that
fails. Use a test server and a test device.

1. **TRNG of the CM55.** It has never been read on a real board, and everything
   below depends on it. Build all three images, the CM55 one with
   `trng_probe.conf` added to its `EXTRA_CONF_FILE`, and flash them in the order
   given in the [README](../README.md#flash). The display must come up as usual.
   Find the address of `bento_trng_selftest` with `arm-zephyr-eabi-nm` in the
   CM55's `zephyr.elf` and read **one word** there over SWD, attached and without
   a halt, as `scripts/screenshot.sh` does: `targets cat1d.cm55`, then
   `mdw <address> 1`. It must be **4**. 1: device not ready. 2: the read failed.
   3: zeros or a repeat. Do not read further: random bytes follow.
2. Build with `--ce-mqtt`, flash all three images. The display, touch and the
   Wi-Fi page must work as before.
3. The log of the radio image (KitProg3 serial port) must show `random numbers
   ready` within a few seconds.
4. Connect Wi-Fi from the display. `bento ce status` must say `no login`.
5. `bento ce login <host> <device-id>`, then the password. It must not appear on
   the terminal. The status must become `connected`, and the count of confirmed
   messages must rise. Check that they arrived on the server.
6. Log in with a wrong password: `device id or password refused`, and no more
   attempts.
7. Log in with a host name that the certificate does not contain: no connection.
8. Reset the board: `no login`, the password is gone.
9. Flash a CM55 image built without `seed.conf` (all three images again) and log
   in: it must stay at `no random numbers, TLS refused`.
10. Leave it connected for an hour with the display in use, then switch the
    access point off and on: it must reconnect by itself.
