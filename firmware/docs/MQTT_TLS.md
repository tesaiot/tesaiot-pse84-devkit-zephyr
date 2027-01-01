# MQTT over TLS to TESAIoT Community Edition

The CM33 non-secure image can publish telemetry to a TESAIoT CE server on
port 8884. The server proves itself with its certificate; the device logs in
with its device id and password. The feature is opt-in (`mqtt.conf`); without
it the image does not change.

## Build

```bash
firmware/scripts/build_tesaiot.sh --ce-mqtt
```

The server's **public** root certificate, `ca-root.pem`, is pasted on the shell
(`bento ce ca`). To build it in instead, add its path after `--ce-mqtt`.

Add `--kit` for the bare kit. This adds `mqtt.conf` to the radio image and
`seed.conf` to the CM55 image. Both are needed.

## Use

On the shell of the radio image, after Wi-Fi is connected:

```text
bento ce ca                           then paste ca-root.pem, one certificate
bento ce login <host> <device-id> [port]   asks for the password, does not show it
bento ce status                       sensors and connection
bento ce logout
bento ce random                       checks the random source, see below
```

`<host>` must be a name or address that the server certificate contains.
Messages go to `device/<device-id>/telemetry` with QoS 1, every
`CONFIG_BENTO_CE_MQTT_INTERVAL_SEC` seconds:

| Field | From |
|---|---|
| `temperature` (degrees C), `humidity` (%) | the SHT4x on the board, read by the CM55 |
| `pressure` (hPa) | the DPS368 on the board, read by the CM55 |
| `uptime_s`, `sent` | counters of the board, not sensors |

A sensor that has given no reading for 10 seconds is left out of the message, and
the shell says `no answer` for it. No value is made up or repeated.

| Status | Meaning |
|---|---|
| no CA certificate | none was pasted or built in |
| clock not set | no NTP answer yet; certificate dates cannot be checked |
| no random numbers, TLS refused | no accepted seed from the CM55: its image lacks `seed.conf`, or its TRNG fails |
| waiting to retry, error -113 (-103 on native_sim) | TLS ended: wrong issuer, name or dates |
| waiting to retry, error -118 (-113 on native_sim) | the host name was not found |
| device id or password refused | stops until the next login |

## Rules the code keeps

- The certificate's issuer, name and dates are always checked. There is no
  option that turns this off.
- The password is typed at run time, kept in RAM only and never printed. After
  a reset it must be typed again, and so must a pasted certificate.
- A pasted certificate with missing characters is refused. It can only be changed
  after `bento ce logout`.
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

`tests/ipc_seed` checks the seed rules and `bento ce random`. Both tests compile the real ring and
CM55 code; only the TRNG is a stand-in.

`tests/ce_mqtt/run_long.sh` keeps a session open on Zephyr's own IP stack (TAP)
and can break the path in between. A lost session comes back by itself; the
pause between attempts grows from 5 to 60 seconds, so it can take a minute after
the server or network is back.

`tests/ce_shell` types the login into the real shell over an emulated UART and
checks that neither the screen nor the history shows the password, also when the
command and the password are pasted together. It also pastes certificates, whole
and damaged, and checks what is said about sensors that do not answer.

## Trying it on a board

The Wi-Fi and CE part has had one short run on a TESAIoT Dev Kit, on 28 December
2026. The board counted 4 messages confirmed by the server. With another CA
certificate it never connected (error -113); with the right one it connected
again. That run did not cover every step below. Among others, no board result is
recorded for a refused wrong password, for a host name that the certificate does
not contain, or for steps 8 to 10.

Go in this order and stop at the first step that fails. Use a test server and a
test device. Build with `--ce-mqtt`, then flash all three images with
`firmware/scripts/flash_all.sh --ce-mqtt` (add `--kit` to both for the bare kit).
The shell is on the KitProg3 serial port, 115200 baud.

1. **Random source of the CM55.** Everything below depends on it. The display must come up as usual and the log
   must show `random numbers ready`. Then `bento ce random` asks the CM55 for 16
   blocks of 32 bytes and throws them away; TLS never uses them. It passes only when
   - it prints `random source: PASS`: 16 of 16 blocks came, none repeats, none has
     all bytes equal, and between 1857 and 2239 of the 4096 bits are 1;
   - it passes three times in a row, with three different marks;
   - after each of two restarts (one reset, one unplugging) it passes again, with a
     mark that none of the runs before has shown;
   - step 9 refuses TLS.

   This finds a source that is dead, stuck, repeating or strongly lopsided. It
   does not prove the quality of the random numbers.
2. The display, touch and the Wi-Fi page must work as before.
3. Connect Wi-Fi from the display. `bento ce status` must say `no login`, and give
   temperature, humidity and pressure that fit the room. Breathe on the board: the
   humidity must rise.
4. `bento ce ca`, then paste `ca-root.pem`: `CA certificate set`.
5. `bento ce login <host> <device-id>`, then the password. It must not appear on
   the terminal. The status must become `connected`, and the count of confirmed
   messages must rise. Check that the values on the server are those of the board.
6. Log in with a wrong password: `device id or password refused`, and no more
   attempts.
7. Log in with a host name that the certificate does not contain: no connection.
8. Reset the board: `no login`; password and certificate are gone.
9. Flash a CM55 image built with `seed_off.conf` after `seed.conf` (all three
   images again), then repeat 3 to 5: `bento ce random` must say FAIL, the sensors
   `no answer`, and the status must stay at `no random numbers, TLS refused`.
10. Leave it connected for an hour with the display in use, then switch the
    access point off and on: it must reconnect by itself.
