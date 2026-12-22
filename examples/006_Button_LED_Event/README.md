# 006 Button LED Event

This standalone CM55 application uses the board's SW1 input and LED0.
A button interrupt schedules a work item 50 ms after the most recent edge.
A stable press toggles LED0 and reports the count. SW1 must settle in the
released state before another press can be counted.

## Build and flash

Set up the pinned workspace with `firmware/scripts/setup_workspace.sh` and
activate its Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/006_Button_LED_Event"
west_workspace="${WEST_TOP:-$HOME/zephyr-pse84}"
openocd_root=/opt/Tools/ModusToolboxProgtools-1.7/openocd
cd "$west_workspace"
west build -d builds/example-006 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd_root/bin/openocd"
west flash -d builds/example-006 --domain enable_cm55 --no-rebuild
west flash -d builds/example-006 --domain 006_Button_LED_Event --no-rebuild
```

Set `openocd_root` to your Infineon OpenOCD installation. Flashing replaces
the running firmware.

## Verify the UART log

Connect at 115200 baud, 8N1. After reset, wait for the startup command list,
then start a fresh capture and send the following commands in order. Wait for
each command's full response before sending the next.

```text
info
button status
led on
led off
help
invalid
```

Save the command-session output and run:

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

Run the command check right after reset, with SW1 untouched. For the physical
check, keep the capture open after the commands, press SW1 once, and observe
LED0 turn on. Run the verifier against that capture with `--button-press`
to require `OK BUTTON PRESSES=1 LED0=ON` after the six command responses.
The UART check confirms the reported state. The LED observation confirms the
physical output.

Source: PSOC_E84_Playground chapter 006, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
