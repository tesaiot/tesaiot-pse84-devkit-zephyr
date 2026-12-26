# MQTT over TLS to TESAIoT Community Edition

The CM33 non-secure image can publish telemetry to a TESAIoT CE server on
port 8884. The server proves itself with its certificate; the device logs in
with its device id and password. The feature is opt-in (`mqtt.conf`); without
it the image does not change.

## Build

Take the server's **public** root certificate (`ca-root.pem`) and add
`mqtt.conf` to the radio image:

```bash
west build -p always -d builds/tesaiot-nsr \
  -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns "$FW/app_cm33_nsr" -- \
  -DZEPHYR_EXTRA_MODULES="$FW" -DSHIELD=tesaiot_base \
  -DEXTRA_CONF_FILE="wifi.conf;mqtt.conf" \
  -DCONFIG_BENTO_CE_CA_FILE='"/path/to/ca-root.pem"'
```

Leave out `-DSHIELD=tesaiot_base` for the bare kit.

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
| no random numbers, TLS refused | no real random source on this core |
| waiting to retry, error -103 | TLS ended: wrong issuer, name or dates |
| device id or password refused | stops until the next login |

## Rules the code keeps

- The certificate's issuer, name and dates are always checked. There is no
  option that turns this off.
- The password is typed at run time, kept in RAM only and never printed. After
  a reset it must be typed again.
- TLS runs on real random numbers or not at all.
- The clock comes from plain NTP, which is not authenticated.

## Test

`tests/ce_mqtt` runs the same source on native_sim against a CE **test**
server; `run.sh` lists the variables it needs. It checks that messages are
confirmed, and that a certificate that is expired, not yet valid, for another
name or from another issuer, a wrong password, an unset clock and a missing CA
file all end without a delivered message.
