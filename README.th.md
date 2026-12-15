<div align="center">

# Zephyr BSP + UI for PSOC Edge

**Zephyr บน TESAIoT Dev Kit: จอ ระบบสัมผัส เซนเซอร์ และ Wi-Fi**

![Developer Preview](https://img.shields.io/badge/status-Developer%20Preview-b84406)
[![Zephyr v4.5.0](https://img.shields.io/badge/Zephyr-v4.5.0-101218)](https://docs.zephyrproject.org/4.5.0/)
[![License](https://img.shields.io/badge/license-Apache--2.0-101218)](LICENSE)

[English](README.md)

<img src="docs/assets/tesaiot-dev-kit.webp" alt="TESAIoT Dev Kit" width="640">

</div>

## repo นี้คืออะไร

PSOC Edge E84 ของ Infineon มีคอร์ Arm สามคอร์ และขับจอสัมผัส 4.3 นิ้วได้
Zephyr รองรับชิปตัวนี้แล้ว แต่ยังไม่รองรับจอ repo นี้จึงเติมส่วนที่ขาด ได้แก่ ไดรเวอร์จอและระบบสัมผัส
การบูตสาม image การรองรับ Dev Kit และหน้าจอที่สร้างด้วย LVGL
ใช้ `west` กับ Zephyr SDK ในการ build โดยไม่ต้องสร้างโปรเจกต์ ModusToolbox

รุ่นนี้เป็น **Developer Preview** โปรดอ่าน[สถานะ](#สถานะ)ก่อนวางแผนใช้งาน

| บอร์ด | ตัวเลือกตอน build |
|---|---|
| TESAIoT Dev Kit (KIT_PSE84_AI บนบอร์ดฐาน QWA309) | ค่าเริ่มต้น |
| KIT_PSE84_AI กับจอ Waveshare 4.3" DSI | `--kit` |

## ควรใช้ repo นี้หรือ SDK

| | repo นี้ | [TESAIoT Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
|---|---|---|
| เหมาะกับ | คนที่ใช้ Zephyr, งานไดรเวอร์และ BSP | งานสอน งานต้นแบบ และผลิตภัณฑ์ |
| ระบบ | Zephyr, `west` | ModusToolbox, FreeRTOS |
| Edge AI, MicroPython, OPTIGA | ยังไม่มี | ใช้ได้ |
| เฟิร์มแวร์สำเร็จรูป | ไม่มี ต้อง build เอง | มี |

## สิ่งที่ได้

- **จอและระบบสัมผัสบน Zephyr** ไดรเวอร์จอ MIPI-DSI และตัวควบคุมสัมผัส พร้อมซอร์สโค้ด
- **การบูตสาม image** CM33 secure, CM33 non-secure และ CM55 build ได้ด้วยคำสั่งเดียว
- **สองบอร์ดจากโค้ดชุดเดียว** Dev Kit เป็น shield ของ Zephyr ที่ต่อบนบอร์ดเปล่า
- **เปิดหน้าจอบนคอมพิวเตอร์ได้** ใช้โค้ดหน้าจอชุดเดียวกัน โดยไม่ต้องมีบอร์ด
- **บันทึกการแก้ปัญหา** [KNOWHOW.md](KNOWHOW.md) รวมปัญหาฮาร์ดแวร์ที่เราเจอและวิธีแก้ (ภาษาอังกฤษ)

<div align="center">
<img src="docs/assets/home-screen.png" alt="หน้า Home ใน simulator" width="560">
<br><sub>หน้า Home ใน simulator ค่าเซนเซอร์เป็นค่าจำลอง</sub>
</div>

## สถานะ

ทดสอบบน TESAIoT Dev Kit ด้วย Zephyr v4.5.0 แล้ว ส่วนบอร์ดเปล่า build ผ่านบน v4.5.0
แต่ทดสอบบนบอร์ดจริงครั้งล่าสุดกับ Zephyr รุ่นก่อนหน้า

| ความสามารถ | สถานะ |
|---|---|
| จอ, สัมผัส, หน้า Home | ใช้ได้บนบอร์ดจริง |
| เซนเซอร์การเคลื่อนไหว ความดัน อุณหภูมิ ความชื้น | ใช้ได้บนบอร์ดจริง |
| เข็มทิศ | ใช้ได้บนบอร์ดจริง ถ้าขึ้น `---` หลัง flash ให้ถอดสายแล้วเสียบใหม่ |
| ตัวต้านทานปรับค่า สวิตช์ และ RGB matrix บน Dev Kit | ใช้ได้บนบอร์ดจริง |
| ค้นหาและเชื่อมต่อ Wi-Fi | ใช้ได้บนบอร์ดจริง ครั้งแรกหลังเปิดเครื่องอาจต่อไม่ติด ระบบจะลองใหม่เอง ถ้าขึ้น "Not connected" ให้กดเชื่อมต่ออีกครั้ง |
| จำรหัสผ่าน Wi-Fi | **ยังใช้ไม่ได้** ต้องกรอกใหม่ทุกครั้งที่เปิดเครื่อง |
| Bluetooth LE | **ยังใช้ไม่ได้** |
| OPTIGA Trust M (หน้า HSM) | **ยังใช้ไม่ได้** หน้าจอเปิดได้และแสดง "NOT CONNECTED" |
| หน้า BentoClaw (บอร์ดเปล่า) | มีเฉพาะหน้าจอ ยังไม่มีข้อมูล |
| Edge AI บน NPU, MicroPython, "Program to Device" จาก BENTO IDE | ไม่มีในรุ่นนี้ ให้ใช้ [Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
| USB host และการอัปเดตผ่านเครือข่าย | ไม่มีในรุ่นนี้ |
| CapSense, CAN, UART / PWM / GPIO บนหัวต่อ, การเก็บข้อมูลใน RRAM | build ผ่าน ยังไม่ได้ทดสอบบนบอร์ด |

**ความปลอดภัย:** อย่าใช้รุ่นนี้ปกป้องข้อมูลสำคัญ เลขสุ่มบน CM33 ฝั่ง non-secure ซึ่งคุม Wi-Fi
มาจากค่าเริ่มต้นคงที่และเดาได้ ส่วน CM55 ใช้ตัวสร้างเลขสุ่มของฮาร์ดแวร์
การบูตตรวจเฉพาะรูปแบบและ hash ของ image ยังไม่ได้ใช้กุญแจลงนาม

## เริ่มใช้งาน

ต้องมี Python 3.12 ขึ้นไป, Git และ
[เครื่องมือพื้นฐานของ Zephyr](https://docs.zephyrproject.org/4.5.0/develop/getting_started/index.html#install-dependencies)
(CMake, Ninja, dtc) บน Linux หรือ macOS และเผื่อพื้นที่ดิสก์ประมาณ 10 GB

```sh
git clone https://github.com/tesaiot/tesaiot-pse84-devkit-zephyr.git
cd tesaiot-pse84-devkit-zephyr

python3 -m venv ~/zephyr-venv
source ~/zephyr-venv/bin/activate
pip install west

# ดาวน์โหลด Zephyr, patch, แพ็กเกจ Python และเฟิร์มแวร์ไร้สาย ลงที่ ~/zephyr-pse84
firmware/scripts/setup_workspace.sh

# ติดตั้งคอมไพเลอร์ Arm (ครั้งเดียว)
(cd ~/zephyr-pse84 && west sdk install -t arm-zephyr-eabi)

# build ทั้งสาม image
firmware/scripts/build_tesaiot.sh --sysbuild          # TESAIoT Dev Kit
firmware/scripts/build_tesaiot.sh --sysbuild --kit    # KIT_PSE84_AI บอร์ดเปล่า
```

ผลลัพธ์อยู่ที่ `~/zephyr-pse84/builds/tesa-all` หรือ `kit-all`

## Flash

การ flash จะเขียนทับเฟิร์มแวร์เดิมบนบอร์ด รวมถึงเฟิร์มแวร์ BENTO
ให้เก็บไฟล์ที่ต้องการใช้ย้อนกลับไว้ก่อน

ติดตั้ง
[ModusToolbox Programming Tools](https://softwaretools.infineon.com/tools/com.ifx.tb.tool.modustoolboxprogtools)
ของ Infineon เพื่อใช้ OpenOCD, ต่อสาย USB ที่ช่อง KitProg3 แล้วรัน

```sh
firmware/scripts/flash_all.sh          # TESAIoT Dev Kit
firmware/scripts/flash_all.sh --kit    # KIT_PSE84_AI บอร์ดเปล่า
```

ถ้าต่อบอร์ดไว้สองตัว ให้ตั้ง `PROBE_SERIAL` เป็นหมายเลข KitProg3 ของบอร์ดที่จะ flash

สคริปต์จะเขียนครบทั้งสาม image ตามลำดับที่ถูกต้อง ถ้าจอยังดับ ให้ถอดสายแล้วเสียบใหม่

## ลองหน้าจอโดยไม่ต้องมีบอร์ด

```sh
./sim/sim.sh setup     # ครั้งแรกครั้งเดียว
./sim/sim.sh window
```

ต้องมี Docker ค่าเซนเซอร์และเครือข่าย Wi-Fi ที่เห็นเป็นค่าจำลอง
ดูรายละเอียดที่ [sim/README.md](sim/README.md)

## แต่ละส่วนทำงานร่วมกันอย่างไร

| Image | คอร์ | หน้าที่ |
|---|---|---|
| `app_cm33_s` | Cortex-M33 Secure | บูตก่อน ตั้งสิทธิ์หน่วยความจำและอุปกรณ์ แล้วปล่อยคอร์อื่นทำงาน |
| `app_cm33_nsr` | Cortex-M33 Non-secure | Wi-Fi และการตั้งนาฬิกาจากอินเทอร์เน็ต |
| `app_cm55` | Cortex-M55 | จอ ระบบสัมผัส หน้าจอผู้ใช้ และเซนเซอร์ |

คอร์ที่คุม Wi-Fi กับคอร์ที่คุมหน้าจอส่งข้อความหากันผ่านหน่วยความจำร่วม

## เอกสาร (ภาษาอังกฤษ)

- [firmware/README.md](firmware/README.md): สถาปัตยกรรม การดีบัก และการทดสอบ
- [firmware/docs/TROUBLESHOOTING.md](firmware/docs/TROUBLESHOOTING.md): วิธีแก้เมื่อมีปัญหา
- [firmware/docs/QWA309_HARDWARE_MAP.md](firmware/docs/QWA309_HARDWARE_MAP.md): ขาและบัสของ Dev Kit
- [CONTRIBUTING.md](CONTRIBUTING.md): วิธีร่วมพัฒนา

## สัญญาอนุญาต

Apache-2.0 ส่วนฟอนต์และอีโมจิมีสัญญาอนุญาตของตัวเอง ดู [NOTICE](NOTICE)
ชื่อและโลโก้ BENTO, TESAIoT และ TESA ไม่รวมอยู่ในสัญญาอนุญาตของโค้ด

ผู้พัฒนา: Assoc. Prof. Wiroon Sriborrirux, สมาคมสมองกลฝังตัวไทย (TESA)
