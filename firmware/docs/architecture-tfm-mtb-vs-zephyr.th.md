# TrustZone / TF-M และ ModusToolbox กับ Zephyr — อธิบายแบบเข้าใจง่าย

เอกสารนี้เป็นพื้นฐานสำหรับการ port เฟิร์มแวร์ BENTO ลงบอร์ด PSOC™ Edge E84
(KIT_PSE84_AI) อธิบาย 3 เรื่องที่กำหนดทุกการตัดสินใจในโปรเจกต์นี้แบบภาษาคน:

1. ชิปมี CPU สองตัว และโมเดลความปลอดภัย (secure/non-secure) คืออะไร
2. TF-M คืออะไร ทำไมต้องพูดถึงบ่อย
3. ModusToolbox (SDK ของ vendor) กับ Zephyr ต่างกันยังไง และทำไมเราเลือก Zephyr

ฉบับภาษาอังกฤษอยู่ไฟล์ข้างกัน: `architecture-tfm-mtb-vs-zephyr.md`

---

## 1. ตัวชิป: CPU สองตัว และการแบ่ง "secure / non-secure"

PSOC Edge E84 มี **CPU Arm สองตัว**:

- **CM33** (Cortex-M33) — คอร์ "ผู้จัดการ" บูตก่อน
- **CM55** (Cortex-M55) — คอร์ "คนทำงาน" ถูกกดค้างไว้ใน reset จนกว่า CM33 จะปล่อย
  ในผลิตภัณฑ์นี้ CM55 ทำหน้าที่วาดจอ + รัน LVGL UI

CM33 รองรับ Arm **TrustZone** ซึ่งแบ่งคอร์ตัวเดียวกันออกเป็นสองโลก:

- **Secure world** — โค้ดที่เชื่อถือได้ แตะได้ทุกอย่าง รวมถึงฮาร์ดแวร์พิเศษที่ตั้งค่า
  การป้องกัน
- **Non-secure world** — โค้ดแอปทั่วไป แตะได้เฉพาะสิ่งที่ secure world "ส่งมอบให้"

เปรียบเทียบ: secure world = ผู้จัดการอาคารที่ถือกุญแจมาสเตอร์ / non-secure world =
ผู้เช่าที่ได้กุญแจเฉพาะห้องของตัวเอง

ฮาร์ดแวร์ที่บังคับกฎนี้มีสองตัว:

- **PPC** (Peripheral Protection Controller) — กำหนดว่า peripheral แต่ละตัว (I2C,
  SDIO, UART, ตัวควบคุมจอ…) เป็นของโลกไหน
- **MPC / SAU** — แนวคิดเดียวกันแต่สำหรับ "หน่วยความจำ"

**ทำไมเรื่องนี้โผล่มาตลอดในโปรเจกต์:** ตัวควบคุมจอ (GFXSS) และหน่วยความจำ framebuffer
(SOCMEM) เริ่มต้นเป็นของ **secure** แต่ CM55 เป็น non-secure — ดังนั้นถ้า secure ยัง
**ไม่ส่งมอบจอ** ให้ non-secure, CM55 ตั้งค่าถูกหมดก็ยัง**จอดำ** เพราะ engine ของจอ
อ่านหน่วยความจำตัวเองไม่ได้ การส่งมอบนี้อยู่ใน `app_cm33_s/src/secure_handoff.c`
(ดู KNOWHOW §4) และกฎเดียวกันนี้คือเหตุผลที่ **WiFi/BLE รันบน CM55 ไม่ได้** (KNOWHOW
§13) เพราะ peripheral ของมัน (SDIO, HCI-UART) เป็นของฝั่ง CM33

---

## 2. TF-M คืออะไร

**TF-M = Trusted Firmware-M** คือ **เฟิร์มแวร์ฝั่ง secure สำเร็จรูปของ Arm** สำหรับ
ชิป Cortex-M ที่มี TrustZone แทนที่จะเขียนโค้ด secure เองเพื่อตั้ง PPC/MPC/SAU และ
ให้บริการความปลอดภัย เราใช้ TF-M ซึ่ง:

- บูตในโลก secure ก่อน
- ตั้งค่าฮาร์ดแวร์ป้องกัน (peripheral/หน่วยความจำอันไหนเป็นของใคร)
- ให้ **บริการ PSA** แก่แอป non-secure ผ่านประตูควบคุม: **Crypto** (สุ่มเลข, แฮช,
  กุญแจ), **Protected Storage / Internal Trusted Storage** (เก็บคีย์แบบกันงัด),
  **Initial Attestation** (โทเคนเซ็นรับรองว่า "อุปกรณ์นี้ของแท้ ไม่ถูกแก้ไข")
- แล้วกระโดดไปที่ **แอป non-secure** ของเรา

ดังนั้น "TF-M build" ของ CM33 จะได้ **สองส่วนรวมเป็นไฟล์เดียว** (`tfm_merged.hex`):
ส่วน TF-M secure **บวกกับ** แอป non-secure ของเรา แอปเราเรียก `psa_*` แล้ว TF-M ทำงาน
ที่ละเอียดอ่อนให้หลังประตู

### สองเส้นทางบูตบนชิปนี้

โปรเจกต์นี้ build CM33 ได้ **สองแบบ** และเลือกได้แค่แบบเดียว เพราะ ROM launch secure
image ได้ **ภาพเดียว**:

| เส้นทาง | Secure image | ใครตั้ง PPC/clock/จอ + ปล่อย CM55 | ใช้กับ |
|---|---|---|---|
| **Plain-secure** | `app_cm33_s` (secure image เล็กๆของเราเอง) | `app_cm33_s` เอง | **build จอที่ทำงานอยู่ตอนนี้** |
| **TF-M** | `tfm_merged` (TF-M + `app_cm33_ns`) | TF-M platform init + แอป NS | net image (WiFi/BLE) |

**จอทำงานได้ตอนนี้บนเส้นทาง plain-secure**: `app_cm33_s` แก้ D-PHY clock + ทำ PPC
hand-off แล้วปล่อย CM55 นี่คือเหตุผลที่เรา**ไม่สลับไป TF-M มั่วๆ** เพราะการสลับจะไปแทน
`app_cm33_s` แล้วต้องย้ายการตั้งค่า secure ของจอเข้าไปใน TF-M platform layer ก่อน
(รายละเอียดใน `wifi-ble-cm33ns.md`)

---

## 3. ModusToolbox กับ Zephyr — ต่างกันตรงไหนจริงๆ

ทั้งคู่คือวิธี build เฟิร์มแวร์ให้ชิปนี้ เฟิร์มแวร์ BENTO ต้นฉบับเป็นโปรเจกต์
**ModusToolbox (MTB)** ส่วนโปรเจกต์นี้ทำใหม่บน **Zephyr**

### สิ่งที่เหมือนกัน
**driver ระดับล่างเหมือนกัน** ทั้งคู่ใช้ **PDL** (Peripheral Driver Library) ของ
Infineon และ source ของ GFXSS/Vivante ซึ่งมาเป็น Zephyr module `hal_infineon`
การใช้มันจาก Zephyr **ไม่ใช่** "การใช้ MTB" แต่คือการใช้ driver library ของ vendor
ที่ทุก OS บนชิปนี้ใช้ ค่า register / เลข clock / รายการ PPC region **เหมือนกันเป๊ะ**
เรา mirror `GeneratedSource` ของ MTB มาตรงๆ (KNOWHOW §0)

### สิ่งที่ต่างกัน

| ด้าน | ModusToolbox (ต้นฉบับ) | Zephyr (โปรเจกต์นี้) |
|---|---|---|
| **Build system** | `make` + fetch `.mtb` libs | `west` + CMake + Kconfig + devicetree |
| **RTOS** | FreeRTOS (`xTaskCreate`) | Zephyr kernel (`K_THREAD_DEFINE`) |
| **Driver** | เรียก PDL/HAL ตรงๆในโค้ดแอป | Zephyr driver model: บรรยายฮาร์ดแวร์ใน **devicetree** แล้วแอปใช้ API กลาง (`i2c_*`, `sensor_*`, `net_mgmt`, `lv_*`) |
| **บรรยายฮาร์ดแวร์** | ไฟล์ C ใน BSP `GeneratedSource` | `.dts` / `.overlay` + Kconfig |
| **Touch input** | แอป poll ตัว touch ใน LVGL task | ปกติใช้ Zephyr input subsystem — แต่ที่นี่ path นั้น crash เลย poll ใน LVGL indev callback แบบ MTB (ดู driver `ft5406_lvgl`) |
| **Connectivity** | FreeRTOS + WHD บน CM33-NS | Zephyr net stack + AIROC WiFi driver บน CM33-NS |
| **Security** | secure project ของ vendor + PDL PPC | `app_cm33_s` (plain) **หรือ** TF-M (`tfm_merged`) |

### ทำไมเลือก Zephyr และแลกมาด้วยอะไร

- **ข้อดี Zephyr:** driver model ที่ portable ไม่ผูก vendor (devicetree), build
  system เดียวข้ามบอร์ด, มี net/BT/sensor/LVGL stack จาก upstream, และไม่ต้องพึ่ง
  MTB IDE เป้าหมายของ port นี้คือ **zero ModusToolbox build dependency** — ใช้แค่
  `west`, Zephyr SDK, และ Infineon programmer สำหรับ flash เท่านั้น
- **ข้อแลก Zephyr:** บอร์ดนี้ใหม่มากสำหรับ Zephyr หลายอย่างที่ MTB BSP ทำให้ "ฟรี"
  (การ route D-PHY refclk, PPC hand-off, การเป็นเจ้าของ peripheral touch/WiFi) ต้อง
  ค้นหา + ทำใหม่เอง การค้นพบเหล่านี้คือสิ่งที่ `KNOWHOW.md` บันทึกไว้

### กฎหนึ่งข้อที่สรุปทั้งหมด

> ไบต์ที่เราเขียนลง register เหมือน MTB เป๊ะ ส่วนที่ยากไม่เคยเป็นเรื่องค่า —
> แต่เป็น **ใครได้รับอนุญาตให้แตะ peripheral แต่ละตัว** (TrustZone/PPC) และ
> **clock ตัวไหนป้อนบล็อกไหน** นั่นแหละคือเรื่องราวทั้งหมดของ port นี้
