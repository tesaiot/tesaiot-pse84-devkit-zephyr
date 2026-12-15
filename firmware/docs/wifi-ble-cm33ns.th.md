# WiFi / BLE ต้องอยู่บน CM33-NS — สถานะ และ blocker ข้อเดียวที่เหลือ

อ่าน `architecture-tfm-mtb-vs-zephyr.th.md` ก่อน ฉบับอังกฤษ: `wifi-ble-cm33ns.md`

> **สถานะเดือนธันวาคม 2026:** การบูตสาม image ที่เอกสารนี้พูดถึงใช้งานได้แล้ว โดยใช้ `app_cm33_s` เป็น image ฝั่ง secure
> และ `app_cm33_nsr` (ไม่ใช้ TF-M) บนฝั่ง non-secure ส่วน Wi-Fi ทำงานบนบอร์ดจริงแล้ว
> งานที่เหลือคือ Bluetooth LE โค้ดอยู่ใน `app_cm33_ns/src/net` และยังไม่ได้ย้ายมาที่ `app_cm33_nsr`

## กฎของฮาร์ดแวร์ (ไม่ใช่เราเลือก)

ชิปวิทยุ CYW55513 ต่อกับชิปผ่าน **SDIO บนบล็อก SDHC0** (WiFi) และ **HCI UART บน
SCB4** (BLE) บนบอร์ดนี้ peripheral สองตัวนั้นถูก **PPC กำหนดให้เป็นของโลก non-secure
CM33 เท่านั้น** — TF-M PPC config ตั้ง `CYCFG_PPC_SECURED_SDHC0 = 0` และ
`CYCFG_PPC_SECURED_SCB4 = 0` การพยายามขับมัน**จาก CM55 จะ bus-fault** เฟิร์มแวร์
ต้นฉบับก็บันทึกเรื่องนี้ไว้ชัด (`.../docs/10-freertos-wifi-ble-migration.md`) จึงรัน
**network stack ทั้งหมด — WiFi, TCP/IP, BLE, MQTT, TLS — บน CM33-NS** แล้วส่งสถานะ
ไปให้ UI ของ CM55 ผ่าน IPC

นี่คือเหตุผลที่ตอนลองรัน BLE บน CM55 เจอ SCB4 interrupt storm และที่ WiFi build บน
CM55 จะ fault ที่ SDHC0 — connectivity ไม่ใช่งานของ CM55 บนซิลิคอนนี้

## สิ่งที่ทำเสร็จแล้ว

- **net image compile + link เขียวบน core ที่ถูกต้อง** `app_cm33_ns` (TF-M target
  `m33/ns`) รับ `src/net/*` ที่ย้ายมา (WiFi manager, BLE NUS, MQTT, net-ready JSON)
  Build: FLASH 41 %, RAM 64 % ของ region m33_data 256 KB — พอดี, node `airoc-wifi`
  bind บน `sdhc0` ฝั่ง **non-secure** commit `0f585c7`
- DT overlay เปิด `&sdhc0` + `airoc-wifi` สำหรับ view m33/ns (BLE ไม่ต้อง overlay —
  `scb4` wire ไว้แล้ว) blobs วิทยุ fetch แล้ว
- **ฝั่ง UI ของ CM55 พร้อม consume แล้ว**: `bento_ui_feed_net_event()` parse
  `bento.net.ready` / `bento.ble.connected` แล้วเปิด icon WiFi/BLE บน top-bar
  ฝั่ง UI ไม่ต้องแก้อะไรเลย

## Blocker ข้อเดียวที่เหลือ: การบูตแบบ 3 image

net image เป็น TF-M — ส่วน secure ของมัน (`tfm_merged`) **คือ secure image** แต่
**จอ** ที่ทำงานอยู่ตอนนี้พึ่ง secure image ของเราเอง `app_cm33_s` ที่ทำ D-PHY clock
fix + PPC hand-off + release CM55 (เส้นทาง plain-secure) และ ROM launch secure image
ได้ **ภาพเดียว** ดังนั้น:

> net image build ได้ แต่การทำให้มัน **boot คู่กับจอที่ทำงานอยู่** มีปมสถาปัตยกรรม:
> จอพึ่ง `app_cm33_s` (plain secure = D-PHY + PPC + release CM55) ขณะที่ TF-M net
> image มี TF-M secure ของตัวเอง — secure สองภาพอยู่ด้วยกันไม่ได้ ทางแก้คือย้ายการ
> ตั้งค่า secure ของจอ (D-PHY, PPC hand-off ของ GFXSS/SOCMEM, release CM55) เข้าไป
> ใน TF-M platform init — `cycfg_ppc` ของ TF-M ส่งมอบ peripheral ส่วนใหญ่ให้
> non-secure อยู่แล้ว (น่าจะครอบคลุม GFXSS/SOCMEM ด้วย) บวกกับให้ `app_cm33_ns`
> release CM55 — แต่เป็น **TF-M path ที่ยังไม่เทสต์ + เสี่ยงพังจอ** จึง**ไม่ flash
> ในรอบ overnight** (เก็บ build ภาพเดียวที่ทำงานได้ไว้)

รูปธรรม — เพื่อทำ WiFi/BLE ให้เสร็จบนฮาร์ดแวร์ ต้องทำใน session ที่มีคนดูแล (ไม่ใช่
overnight เพราะอาจทำจอดำ):

1. ย้ายการตั้งค่า secure ของ `app_cm33_s` (`dphy_refclk.c`, `secure_handoff.c`,
   release CM55) เข้า **TF-M platform layer** ของ `pse84` และยืนยันว่า PPC config
   ของ TF-M เปิด GFXSS + SOCMEM ให้ non-secure แล้ว (น่าจะใช่ — เพราะ AIROC/SDHC0
   hand-off ทำงานแบบเดียวกัน) หรือ release CM55 จาก `app_cm33_ns` แล้วทำ D-PHY ที่นั่น
2. เพิ่ม **cross-core IPC feeder**: ขยาย ring `bento_ipc` (shared-SRAM, CM33→CM55)
   ให้มี net-status message (bump `BENTO_IPC_VERSION`), ให้ `net_ready.c` push จาก
   CM33-NS, และตัวรับเล็กๆบน CM55 เรียก `bento_ui_feed_net_event()` — ส่วนที่เหลือ
   มีครบแล้ว
3. flash **สาม** image — `app_cm33_ns` (`tfm_merged.hex`) + `app_cm55` (build ใหม่
   แบบ UART-less, ถอด net) + secure image — แล้ว bring-up `bento wifi connect
   <ssid> <psk>` บน shell ของ CM33-NS ดู `wifi: associated` → DHCP bind →
   `bento.net.ready`

ความไม่แน่นอนของฮาร์ดแวร์ในขั้นที่ 3 (จากบันทึกของ reference เอง): การ download BT
`.hcd` patchram ผ่าน SCB4 ที่ 115200 ช้าและยังไม่เทสต์บนซิลิคอนนี้ และ **coexistence**
ของ WiFi+BLE บน CYW55513 ตัวเดียว (แชร์ SDIO firmware + สลับเวลาใช้เสาอากาศ) ยังไม่มี
ใครพิสูจน์ใน upstream

## สรุป

WiFi/BLE **ปลดล็อกเชิงสถาปัตยกรรมแล้ว และพิสูจน์ว่า build ได้บน core ที่ถูกต้อง** ที่
เหลือคือ boot-integration + bring-up บนซิลิคอน ซึ่งจงใจกันออกจาก unattended run เพราะ
อาจทำจอที่ทำงานอยู่พัง icon WiFi/BLE บน top-bar จะยังปิดจนกว่า feeder จะต่อและ 3-image
boot จะพิสูจน์ได้
