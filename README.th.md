# Zephyr BSP + UI สำหรับ PSOC Edge (Developer Preview)

[English](README.md)

เฟิร์มแวร์ Zephyr RTOS สำหรับ PSOC Edge E84 มีจอ MIPI-DSI, ระบบสัมผัส, หน้าจอ LVGL,
เซนเซอร์ และ Wi-Fi ใช้ `west` กับ Zephyr SDK ในการ build โดยไม่ต้องสร้างโปรเจกต์ ModusToolbox

รุ่นนี้เป็นรุ่นทดลองสำหรับนักพัฒนา ยังไม่ใช่รุ่นใช้งานจริง และมีหลายส่วนที่ยังใช้ไม่ได้
กรุณาอ่านตารางสถานะก่อนนำไปใช้

ถ้าต้องการ SDK แบบ ModusToolbox + FreeRTOS ดูที่
[tesaiot-pse84-devkit-sdk](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk)

## บอร์ดที่รองรับ

| บอร์ด | ตัวเลือกตอน build |
|---|---|
| TESAIoT Dev Kit (KIT_PSE84_AI บนบอร์ดฐาน QWA309) | ค่าเริ่มต้น |
| KIT_PSE84_AI กับจอ Waveshare 4.3" DSI | `--kit` |

ใช้ Zephyr v4.5.0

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
| MicroPython | เป็น build ทดลองแยกต่างหาก ไม่รวมในชุดนี้ |
| "Program to Device" จาก BENTO IDE | **ยังใช้ไม่ได้** ทั้ง MicroPython และ C หน้า Playground ที่ยังไม่เสร็จถูกปิดไว้ |
| USB host และการอัปเดตผ่านเครือข่าย | ไม่มีในรุ่นนี้ |
| CapSense, CAN, UART / PWM / GPIO บนหัวต่อ, การเก็บข้อมูลใน RRAM | build ผ่าน ยังไม่ได้ทดสอบบนบอร์ด |

**ความปลอดภัย:** อย่าใช้รุ่นนี้ปกป้องข้อมูลสำคัญ เลขสุ่มบน CM33 ฝั่ง non-secure ซึ่งคุม Wi-Fi
มาจากค่าเริ่มต้นคงที่และเดาได้ ส่วน CM55 ใช้ตัวสร้างเลขสุ่มของฮาร์ดแวร์
การบูตตรวจเฉพาะรูปแบบและ hash ของ image ยังไม่ได้ใช้กุญแจลงนาม

## Build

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
./sim/sim.sh window
```

ต้องมี Docker ดูรายละเอียดที่ [sim/README.md](sim/README.md)

## สัญญาอนุญาต

Apache-2.0 ส่วนฟอนต์และอีโมจิมีสัญญาอนุญาตของตัวเอง ดู [NOTICE](NOTICE)
ชื่อและโลโก้ BENTO, TESAIoT และ TESA ไม่รวมอยู่ในสัญญาอนุญาตของโค้ด

ผู้พัฒนา: Assoc. Prof. Wiroon Sriborrirux, สมาคมสมองกลฝังตัวไทย (TESA)
