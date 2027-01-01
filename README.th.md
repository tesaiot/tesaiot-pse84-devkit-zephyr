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

PSOC Edge E84 ของ Infineon มีสองคอร์ Arm (Cortex-M33 ที่มี TrustZone รันอิมเมจ Secure และ Non-secure กับ Cortex-M55) และขับจอสัมผัส 4.3 นิ้วได้
Zephyr รองรับชิปตัวนี้แล้ว แต่ยังไม่รองรับจอ repo นี้จึงเติมส่วนที่ขาด ได้แก่ ไดรเวอร์จอและระบบสัมผัส
การบูตสาม image การรองรับ Dev Kit และหน้าจอที่สร้างด้วย LVGL
ใช้ `west` กับ Zephyr SDK ในการ build โดยไม่ต้องสร้างโปรเจกต์ ModusToolbox

รุ่นนี้เป็น **Developer Preview** โปรดอ่าน[สถานะ](#สถานะ)ก่อนวางแผนใช้งาน

| บอร์ด | ตัวเลือกตอน build |
|---|---|
| TESAIoT Dev Kit (KIT_PSE84_AI บนบอร์ดฐาน QWA309) | ค่าเริ่มต้น |
| KIT_PSE84_AI กับจอ Waveshare 4.3" DSI | `--kit` |

## Zephyr กับ PSOC Edge

[Zephyr](https://docs.zephyrproject.org/4.5.0/introduction/index.html) เป็นระบบปฏิบัติการเรียลไทม์แบบโอเพนซอร์ส
ใช้สัญญา Apache-2.0 จุดเด่นหลักคือ

- **โค้ดชุดเดียว ใช้ได้หลายชิป** Arm, RISC-V, Xtensa, x86 และสถาปัตยกรรมอื่นใช้ API ชุดเดียวกัน
- **อธิบายฮาร์ดแวร์เป็นข้อมูล** Devicetree ระบุขาและอุปกรณ์ ส่วน Kconfig เลือกความสามารถ เวลาเปลี่ยนบอร์ดจึงแทบไม่ต้องแก้โค้ดแอป
- **เคอร์เนลแบบเรียลไทม์** มีเธรด ตัวจัดตารางงานหลายแบบ คิวข้อความ ตัวจับเวลา และการจัดการพลังงาน
- **มีระบบเครือข่ายในตัว** IPv4, IPv6, TLS, MQTT, CoAP, HTTP, Wi-Fi และ Bluetooth LE มาจากโครงการเดียวกัน
- **ป้องกันหน่วยความจำ** แยกหน่วยความจำของแต่ละเธรด ตรวจ stack ล้น และรองรับ Arm TrustZone
- **มีเครื่องมือทดสอบ** ใช้ twister และ native simulator ทดสอบโค้ดได้โดยไม่ต้องมีบอร์ด

<div align="center">
<img src="docs/assets/zephyr-architecture.png" alt="สถาปัตยกรรมของ Zephyr" width="520">
<br><sub>สถาปัตยกรรมของ Zephyr ภาพจาก Zephyr Project (Apache-2.0) ภาพนี้แสดง Zephyr ทั้งระบบ ส่วนที่ใช้ได้ใน repo นี้ดูที่<a href="#สถานะ">สถานะ</a></sub>
</div>

**Zephyr รองรับ PSOC Edge อย่างเป็นทางการแล้ว** โดยมีบอร์ด PSOC Edge E84 ของ Infineon สองรุ่นคือ
[KIT_PSE84_AI](https://docs.zephyrproject.org/4.5.0/boards/infineon/kit_pse84_ai/doc/index.html) และ
[KIT_PSE84_EVAL](https://docs.zephyrproject.org/4.5.0/boards/infineon/kit_pse84_eval/doc/index.html) ตั้งแต่รุ่น 4.3
TESAIoT Dev Kit ใช้ KIT_PSE84_AI เป็นแกน จึงต่อยอดจากส่วนนี้ได้ทันที

## ควรใช้ repo นี้หรือ SDK

| | repo นี้ | [TESAIoT Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
|---|---|---|
| เหมาะกับ | คนที่ใช้ Zephyr, งานไดรเวอร์และ BSP | งานสอน งานต้นแบบ และผลิตภัณฑ์ |
| ระบบ | Zephyr, `west` | ModusToolbox, FreeRTOS |
| Edge AI, MicroPython, OPTIGA | ยังไม่มี | ใช้ได้ |
| เฟิร์มแวร์สำเร็จรูป | ไม่มี ต้อง build เอง | มี |

## สิ่งที่ repo นี้เพิ่มให้

เทียบกับ Zephyr v4.5.0 ตามที่เผยแพร่

|  | Zephyr v4.5.0 | repo นี้ |
|---|---|---|
| จอ MIPI-DSI 4.3 นิ้ว | ไม่มีไดรเวอร์สำหรับส่วนขับจอของ PSOC Edge | มีไดรเวอร์ที่ใช้ display API ของ Zephyr |
| ระบบสัมผัสของจอ | ยังไม่ได้ตั้งค่าไว้ | ใช้กับ LVGL ได้ |
| Wi-Fi บน CM33 ฝั่ง non-secure | target นี้ของ KIT_PSE84_AI ยังไม่มีอุปกรณ์ Wi-Fi | ค้นหา เชื่อมต่อ และตั้งนาฬิกาได้ |
| Zephyr สาม image ทำงานพร้อมกัน | ฝั่ง secure ใช้ TF-M และต้อง build แยกกัน | ทั้งสาม image เป็น Zephyr และ build ด้วยคำสั่งเดียว |
| TESAIoT Dev Kit | ไม่มีในรายการ | เป็น shield ของ Zephyr: ตัวต้านทานปรับค่า สวิตช์ RGB matrix |
| ข้อความไทยใน LVGL | ไม่มีการจัดตำแหน่งสระและวรรณยุกต์ไทย | จัดตำแหน่งสระและวรรณยุกต์ที่ซ้อนกันแบบที่พบบ่อยให้ |
| เปิดหน้าจอนี้โดยไม่ต้องมีบอร์ด | มีเฉพาะตัว simulator | โค้ดหน้าจอชุดเดียวกับบนบอร์ดเปิดเป็นหน้าต่างได้ |

[KNOWHOW.md](KNOWHOW.md) บันทึกปัญหาฮาร์ดแวร์ที่เราเจอและวิธีแก้ (ภาษาอังกฤษ)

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
| ส่งค่าเซนเซอร์เข้า TESAIoT Community Edition ด้วย MQTT ผ่าน TLS | เปิดใช้ด้วย `--ce-mqtt` ลองบน Dev Kit จริงสั้น ๆ หนึ่งรอบ เซิร์ฟเวอร์ยืนยัน 4 ข้อความ และบอร์ดไม่ต่อเมื่อใบรับรอง CA ผิด ขั้นตอนอื่นยังไม่มีผลบันทึกจากบอร์ดจริง ดู[คู่มือ](docs/TESAIOT_CE_GUIDE.th.md) |
| Bluetooth LE | **ยังใช้ไม่ได้** |
| OPTIGA Trust M (หน้า HSM) | **ยังใช้ไม่ได้** หน้าจอเปิดได้และแสดง "NOT CONNECTED" |
| หน้า BentoClaw (บอร์ดเปล่า) | มีเฉพาะหน้าจอ ยังไม่มีข้อมูล |
| Edge AI บน NPU, MicroPython, "Program to Device" จาก BENTO IDE | ไม่มีในรุ่นนี้ ให้ใช้ [Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
| USB host และการอัปเดตผ่านเครือข่าย | ไม่มีในรุ่นนี้ |
| CapSense, CAN, UART / PWM / GPIO บนหัวต่อ, การเก็บข้อมูลใน RRAM | build ผ่าน ยังไม่ได้ทดสอบบนบอร์ด |

**ความปลอดภัย:** อย่าใช้รุ่นนี้ปกป้องข้อมูลสำคัญ ในการ build แบบปกติ เลขสุ่มบน CM33 ฝั่ง non-secure
ซึ่งคุม Wi-Fi มาจากค่าเริ่มต้นคงที่และเดาได้ ส่วน CM55 ใช้ตัวสร้างเลขสุ่มของฮาร์ดแวร์
ยกเว้นการ build ด้วย `--ce-mqtt` ซึ่ง CM33 ฝั่งนี้รับค่าเริ่มต้นจากตัวสร้างเลขสุ่มของ CM55
ถ้าไม่ได้ค่านั้นจะไม่ต่อ TLS (ทดสอบในระบบจำลองแล้ว ยังไม่ได้ทดสอบบนบอร์ด) การตรวจค่าที่ได้รับไม่ได้พิสูจน์คุณภาพของเลขสุ่ม
([MQTT_TLS.md](firmware/docs/MQTT_TLS.md))
การบูตตรวจเฉพาะรูปแบบและ hash ของ image ยังไม่ได้ใช้กุญแจลงนาม

## เริ่มใช้งาน

ต้องมี Python 3.12 ขึ้นไป, Git และ
[เครื่องมือพื้นฐานของ Zephyr](https://docs.zephyrproject.org/4.5.0/develop/getting_started/index.html#install-dependencies)
(CMake, Ninja, dtc) บน Linux หรือ macOS และเผื่อพื้นที่ดิสก์ประมาณ 10 GB
บน Ubuntu 24.04 ให้ติดตั้ง `python3-dev` ด้วย ถ้าไม่มี `setup_workspace.sh`
จะหยุดกลางทางเพราะหา `Python.h` ไม่พบ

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

### โครงสร้างโค้ด

```text
firmware/
  app_cm33_s/       image ฝั่ง secure: บูตก่อน
  app_cm33_nsr/     image ฝั่ง non-secure: Wi-Fi นาฬิกา
  app_cm55/         image หน้าจอ: จอ สัมผัส เซนเซอร์
  app_sim/          หน้าจอชุดเดียวกันบนคอมพิวเตอร์
  boards/shields/   shield ของ TESAIoT Dev Kit
  drivers/          จอ สัมผัส CapSense RGB matrix
  modules/          หน้าจอ ข้อความระหว่างคอร์ ฟอนต์
  patches/          ส่วนที่แก้ใน Zephyr และโมดูล
  scripts/          ติดตั้ง build flash ทดสอบ
  tests/            ชุดทดสอบที่ CI รัน
sim/                ตัวเปิด simulator และชุดไล่ดูหน้าจอ
docs/               หน้าเว็บของโครงการ
```

| ถ้าจะเพิ่มหรือแก้ | ไปที่ |
|---|---|
| หน้าจอใหม่ | `firmware/modules/bento_ui` |
| ไดรเวอร์ใหม่ | `firmware/drivers` |
| ขาและอุปกรณ์ของ Dev Kit | `firmware/boards/shields/tesaiot_base` |
| โค้ด Wi-Fi และเครือข่าย | `firmware/app_cm33_nsr` |

## ชวนมาช่วยกันพัฒนา

รุ่นนี้ยังไม่เสร็จ และเราอยากให้นักพัฒนามาช่วยกันทำต่อ เลือกงานจากตารางนี้ หรือเสนองานของคุณเองก็ได้

| งาน | เริ่มอ่านที่ | สิ่งที่ต้องมี |
|---|---|---|
| จำรหัสผ่าน Wi-Fi หลังเปิดเครื่องใหม่ | [firmware/docs/STORAGE.md](firmware/docs/STORAGE.md) | บอร์ดใดก็ได้ |
| เลขสุ่มจริงบน CM33 ฝั่ง non-secure | [KNOWHOW.md §14](KNOWHOW.md#14-trng-entropy--dead-end-analysis-read-before-writing-a-trng-driver) | บอร์ดใดก็ได้ |
| Bluetooth LE | [firmware/docs/wifi-ble-cm33ns.md](firmware/docs/wifi-ble-cm33ns.md) | บอร์ดใดก็ได้ |
| ให้ Wi-Fi ต่อติดตั้งแต่ครั้งแรกหลังเปิดเครื่อง | [firmware/app_cm33_nsr/src/wifi_service.c](firmware/app_cm33_nsr/src/wifi_service.c) | บอร์ดใดก็ได้ |
| ทดสอบ CapSense, CAN และ UART, PWM, GPIO บนหัวต่อ | [firmware/docs/QWA309_HARDWARE_MAP.md](firmware/docs/QWA309_HARDWARE_MAP.md) | Dev Kit |
| ทดสอบบอร์ดเปล่ากับ Zephyr v4.5.0 | [firmware/README.md](firmware/README.md) | KIT_PSE84_AI กับจอ |
| วาดภาพด้วย GPU (มีโค้ดแล้ว แต่ยังปิดไว้) | [firmware/modules/vglite/Kconfig](firmware/modules/vglite/Kconfig) | บอร์ดใดก็ได้ |
| ส่งสิ่งที่เราแก้กลับไปที่ Zephyr | [firmware/docs/UPSTREAM_ISSUES.md](firmware/docs/UPSTREAM_ISSUES.md) | บอร์ดใดก็ได้ |
| หน้าจอ ข้อความไทย และเอกสาร | [sim/README.md](sim/README.md) | ไม่ต้องมีบอร์ด |

ขั้นตอนการร่วมพัฒนา

1. [เปิด issue](https://github.com/tesaiot/tesaiot-pse84-devkit-zephyr/issues) บอกว่าจะทำเรื่องอะไร เป็นภาษาไทยหรืออังกฤษก็ได้ เพื่อไม่ให้ทำงานซ้ำกัน
2. Fork repo แล้วแยก branch โดยให้ pull request หนึ่งอันแก้เรื่องเดียว
3. Build ให้ผ่านทั้งสองบอร์ด ส่วน CI จะ build ซ้ำ รันชุดทดสอบ และไล่ดูหน้าจอให้
4. เขียนใน pull request ว่าทดสอบอะไรและบนบอร์ดไหน ถ้า build อย่างเดียวก็บอกตามนั้นได้

ถ้าไม่มีบอร์ด ให้เริ่มจาก[หน้าจอใน simulator](#ลองหน้าจอโดยไม่ต้องมีบอร์ด) การส่งผลทดสอบจากบอร์ดจริงก็ช่วยได้มาก
แม้ไม่ได้เขียนโค้ด ถ้าสิ่งที่แก้ควรอยู่ใน Zephyr เอง เราอยากส่งกลับไปที่นั่น เพื่อให้ผู้ใช้ PSOC Edge ทุกคนได้ใช้

กติกาทั้งหมดอยู่ใน [CONTRIBUTING.md](CONTRIBUTING.md) (ภาษาอังกฤษ)

## เอกสาร (ภาษาอังกฤษ)

- [firmware/README.md](firmware/README.md): สถาปัตยกรรม การดีบัก และการทดสอบ
- [docs/TESAIOT_CE_GUIDE.th.md](docs/TESAIOT_CE_GUIDE.th.md): ส่งค่าเซนเซอร์เข้า TESAIoT Community Edition ทีละขั้น (ภาษาไทย)
- [firmware/docs/MQTT_TLS.md](firmware/docs/MQTT_TLS.md): รายละเอียดทางเทคนิคและการทดสอบ
- [firmware/docs/TROUBLESHOOTING.md](firmware/docs/TROUBLESHOOTING.md): วิธีแก้เมื่อมีปัญหา
- [firmware/docs/QWA309_HARDWARE_MAP.md](firmware/docs/QWA309_HARDWARE_MAP.md): ขาและบัสของ Dev Kit
- [CONTRIBUTING.md](CONTRIBUTING.md): วิธีร่วมพัฒนา

## สัญญาอนุญาต

Apache-2.0 ส่วนฟอนต์และอีโมจิมีสัญญาอนุญาตของตัวเอง ดู [NOTICE](NOTICE)
ชื่อและโลโก้ BENTO, TESAIoT และ TESA ไม่รวมอยู่ในสัญญาอนุญาตของโค้ด

ผู้พัฒนา: Assoc. Prof. Wiroon Sriborrirux, สมาคมสมองกลฝังตัวไทย (TESA)
