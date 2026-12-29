# Standalone Zephyr examples

All 26 planned examples are present on `example/playground` and passed their
recorded PSoC Edge E84 AI Kit tests within the scope of each example. Follow
the chapter README for its Zephyr workspace, board target, and test procedure.

## Tested examples

- [001 Hello World](001_Hello_World/README.md) prints a boot greeting on the KitProg3 UART.
- [002 LED Blink Serial Control](002_LED_Blink_Serial_Control/README.md) changes the LED blink state and period over UART.
- [003 I2C Sensor Self-Test](003_I2C_Sensor_Self_Test/README.md) checks the three onboard I2C sensors.
- [004 Environment Monitor](004_Environment_Monitor/README.md) reads temperature, humidity, and pressure over UART.
- [005 IMU Motion Monitor](005_IMU_Motion_Monitor/README.md) reads BMI270 acceleration and angular velocity over UART.
- [006 Button LED Event](006_Button_LED_Event/README.md) toggles LED0 on an SW1 press and reports the event over UART.
- [009 PDM Microphone](009_PDM_Microphone/README.md) captures mono and stereo PCM on the onboard microphones.
- [010 Wi-Fi SSID Scan](010_WiFi_SSID_Scan/README.md) lists nearby networks with their signal strength and channel.
- [011 Bluetooth LE Advertiser](011_Bluetooth_LE_Advertiser/README.md) controls advertising and exposes Nordic UART Service.
- [012 CM55 to CM33-NS PSA Mailbox Relay](012_CM55_CM33_IPC_Mailbox/README.md) verifies 100 ordered requests across the cores.
- [013 External Flash Raw Access](013_External_Flash_Raw_Access/README.md) writes and verifies a pattern in external QSPI scratch space.
- [014 LittleFS Storage](014_LittleFS_Storage/README.md) verifies a text-file lifecycle and persistence across reboot.
- [015 Device Settings CRC](015_Device_Settings_CRC/README.md) verifies FCB settings persistence across reboot.
- [016 Secure Crypto Services](016_Secure_Crypto_Services/README.md) verifies TF-M PSA Crypto operations.
- [017 LVGL Waveshare 4.3-inch Display](017_LVGL_Waveshare_4_3_Display/README.md) renders text and reports DSI and framebuffer status.
- [018 LVGL Waveshare Touch Input](018_LVGL_Waveshare_Touch_Input/README.md) drives an LVGL button from the FT5406 touchscreen.
- [019 LVGL Animated Waveform](019_LVGL_Animated_Waveform/README.md) renders a BMI270-controlled particle-fluid animation.
- [020 Kalman Artificial Horizon](020_Kalman_Artificial_Horizon/README.md) displays attitude, relative heading, and barometric data.
- [021 BGT60TR13C Radar](021_Radar_BGT60TR13C/README.md) verifies radar FIFO transport and raw ADC acquisition.
- [022 Radar AI Gestures](022_Radar_AI_Gestures/README.md) runs local DEEPCRAFT gesture inference on the CM55.
- [023 AES-256-GCM Encrypted Files](023_AES256_GCM_Encrypted_Files/README.md) verifies authenticated files and reboot persistence.
- [024 AES-128-GCM Encrypted Files](024_AES128_GCM_Encrypted_Files/README.md) verifies authenticated files in its own partition.
- [025 ChaCha20-Poly1305 Encrypted Files](025_ChaCha20_Poly1305_Encrypted_Files/README.md) verifies authenticated files in its own partition.
- [026 Encrypted Sensor Logger](026_Encrypted_Sensor_Logger/README.md) records and verifies authenticated sensor data.
- [027 Storage Resilience and Factory Reset](027_Storage_Resilience_Factory_Reset/README.md) verifies a dedicated encrypted storage reset.
- [028 Secure BLE Pairing and Bonding](028_Secure_BLE_Pairing_Bonding/README.md) verifies encrypted NUS and persistent bonds.

## Roadmap slots 007 and 008

- **007 Magnetometer** is covered by the BMM350 I3C integration in
  [020 Kalman Artificial Horizon](020_Kalman_Artificial_Horizon/README.md).
  The board test verified live magnetometer operation.
- **008 Radar** is covered by the FIFO and ADC acquisition tests in
  [021 BGT60TR13C Radar](021_Radar_BGT60TR13C/README.md) and the continuous
  inference and desktop numerical comparison in
  [022 Radar AI Gestures](022_Radar_AI_Gestures/README.md).

The total counts the 26 implemented example directories once.

## Pending hardware checks

- [x] **002**. LED0 blinking was visually confirmed on the board.
- [x] **006**. One SW1 press visibly turned LED0 on. UART recorded exactly
  one debounced event with `PRESSES=1 LED0=ON`.
- [ ] Check sensor calibration and measurement accuracy in **003–005**.
- [ ] Verify acoustic response and microphone channel identity in **009**.
  Mono and stereo PCM buffer delivery passed.
- [ ] Verify over-the-air discovery and NUS data exchange in **011**.
  Chapter **028** separately passed encrypted loopback and bond reuse after reboot.
- [x] **017**. All three demo text lines were visible and legible on the LCD.
- [x] **018**. The LCD showed **Button clicked!** and the visible counter
  increased after a tap. UART recorded the touch and LVGL click.
- [x] **019**. The fluid animated on the LCD and moved toward the lowered side
  during a physical tilt. UART recorded a 278 mg acceleration change.
- [ ] **020**. Check visible LCD output, mounting, orientation, and calibrated
  north heading.
- [ ] Measure classification accuracy with real human gestures in **022**.
- [ ] Verify FCB behavior with deliberately corrupted records in **015**.
- [ ] Run physical power-cut, full-capacity, and endurance tests on disposable
  storage for **023–027**. Existing reboot tests used software resets.
- [ ] Confirm the visible dashboard and physical RECORD and STOP + SAVE
  controls in **026**. Run an extended soak on the imported build and
  measure sample gaps.
