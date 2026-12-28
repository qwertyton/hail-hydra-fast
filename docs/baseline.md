# Baseline & microbenchmarks (Phase 0)

วัดเมื่อ 2026-12-29 บนเครื่อง dev:

| รายการ | ค่า |
|---|---|
| OS | Windows 11 IoT Enterprise LTSC (10.0.26100) x64 |
| CPU / RAM | AMD Ryzen 5 2600X (6C/12T) / 32 GB |
| MuMu Player | `C:\Program Files\Netease\MuMuPlayer` (instance 0, Android 15) |
| ADB serial | `127.0.0.1:16384` (server `127.0.0.1:5037`) |
| จอเกม | 1600x900 (ภาพ PNG/raw จาก MuMu) |
| Reference | `D:\project\hail-hydra\hail-hydra.exe` (PyInstaller, รันสำเนาใน temp เพื่อไม่แตะโปรเจกต์เดิม) |
| Python microbench | `C:\Users\smcl\AppData\Local\Python\pythoncore-3.14-64\python.exe` + `cv2` 5.0.0 (bundled ในโปรเจกต์เดิม) |
| C++ toolchain | MSVC 14.44.35207 (v143), Windows SDK 10.0.26100.0, CMake 4.5.2, Ninja 1.13.2, vcpkg `x64-windows-static`, OpenCV 4.14.0 |

> ระหว่างวัดมี GUI บอทเดิมของเจ้าของเครื่องรันอยู่ (ไม่ได้สั่ง `tap/swipe/start/run`
> กับอุปกรณ์เพื่อไม่รบกวน) — คำสั่งที่วัดเป็นแบบอ่านอย่างเดียว (`info`, `shot`, `find`)

## 1. Legacy CLI (wall-clock ต่อ process, รวม startup ของ exe เดิม)

| คำสั่ง | n | median | min–max | หมายเหตุ |
|---|---:|---:|---|---|
| `info` (cold) | 1 | 2844.9 ms | — | รันครั้งแรกหลัง boot |
| `info` | 6 | 351.1 ms | 329.0–393.0 ms | |
| `accounts` | 8 | 352.8 ms | 335.0–645.5 ms | เกือบทั้งหมดคือ startup |
| `shot` (live screencap → PNG) | 8 | 342.4 ms | 322.8–381.1 ms | 1600x900 |
| `find tap_to_skip` (live screencap + match + annotate) | 8 | 371.8 ms | 328.4–484.3 ms | |
| `find tap_to_skip --source source.png` | 8 | 349.0 ms | 329.4–391.4 ms | ไม่มี ADB เลย → เป็น startup + vision |

ข้อสังเกต: startup ของ exe เดิม ~330–350 ms (PyInstaller onedir) เป็นต้นทุนหลักของทุกคำสั่ง CLI

## 2. Legacy vision (`bot/vision.py`, `cv2` 5.0.0, threads=12, ภาพ 1600x900)

วัด `Vision.find(screen, name, threshold=0.0)` โดย `clear_cache()` ทุกครั้ง (median ของ 10 รอบ หลัง warmup 2 รอบ) บน `screenshots\20261229_012123.png`

| template | โหมด | region (sidecar) | ขนาด | median | คะแนนที่พบ |
|---|---|---|---:|---:|---|
| `menu_open_btn` | rgb | 1490,180,1600,300 | 50x50 | 2.20 ms | 0.8535 |
| `popup_close` | gray (เต็มจอ) | — | 48x48 | 77.98 ms | 0.6227 |
| `tap_to_skip` | white_text | 1380,0,1600,90 | 120x40 | 3.98 ms | 0.3610 |
| `auto_label_off` | white_text | 1480,440,1600,492 | 74x24 | 2.20 ms | 0.9532 |
| `interact_pill` | rgb | 650,200,1350,680 | 26x60 | 45.13 ms | 0.5864 |
| `item_use_btn` | rgb | 1040,550,1280,670 | 124x53 | 3.33 ms | 0.2222 |
| `attack_btn` | rgb | 1040,760,1190,890 | 66x66 | 2.54 ms | 0.6352 |

ข้อสังเกต: template ที่มี `region` เล็กจะเร็วมาก; `gray` ที่สแกนเต็มจอคือตัวที่แพง (~78 ms) — เป้าหมาย Phase 6 คือ batch/frame cache/preload

## 3. Legacy OCR (`bot/ocr.ps1` ผ่าน PowerShell 5.1, `bot.ocr.ocr_lines`)

| ภาพ | n | median | ผลลัพธ์ |
|---|---:|---:|---|
| `screenshots\login_state.png` | 4 | 2561.7 ms | 5 บรรทัด |
| `screenshots\now_1558.png` | 4 | 2599.1 ms | 4 บรรทัด |

เป้าหมาย Phase 6: WinRT in-process ≤ 300 ms (ดู `SPEC.md` §7.2)

## 4. Legacy ADB transport (spawn `adb.exe` vs raw socket)

วัดด้วย `tools\legacy_bench.py transport --serial 127.0.0.1:16384 -n 15` (spawn = `adb.exe -s <serial> ...`,
socket = raw ADB server protocol ไป `127.0.0.1:5037`, เปิด connection ใหม่ต่อคำสั่งเหมือนกันทั้งคู่)

| คำสั่ง | วิธี | n | median | p95 | mean | ข้อมูล |
|---|---|---:|---:|---:|---:|---|
| `shell echo hi` | spawn `adb.exe` | 15 | 67.4 ms | 128.5 ms | 77.4 ms | |
| `shell echo hi` | raw socket | 15 | 13.3 ms | 37.4 ms | 17.2 ms | ≈ 20% ของเวลา spawn |
| foreground (`dumpsys window \| grep ...`) | spawn `adb.exe` | 7 | 100.7 ms | 154.3 ms | 107.3 ms | |
| foreground | raw socket | 7 | 51.0 ms | 134.2 ms | 64.8 ms | |
| `exec-out screencap` (raw 1600x900, 5,760,016 bytes) | spawn `adb.exe` | 5 | 417.8 ms | 440.0 ms | 418.5 ms | ~13.1 MB/s |
| `exec:screencap` (raw 1600x900, 5,760,016 bytes) | raw socket | 5 | 369.8 ms | 385.1 ms | 361.4 ms | ~16.5 MB/s (≈ −11%) |

ข้อสังเกต: `screencap` ฝั่งอุปกรณ์กินเวลา ~350 ms อยู่แล้ว การตัด spawn `adb.exe` ช่วยได้ชัดกับคำสั่ง
เล็ก ๆ (tap/shell/foreground ~2–5×) แต่ภาพแคปต้องลด overhead ฝั่ง decode/copy และ pipeline เพิ่มใน Phase 6

> หมายเหตุ: `Legacy OCR` ใช้ `ocr.ps1` (PowerShell 5.1 + WinRT ผ่าน reflection) ~2.56 วินาที/ภาพ
> ส่วน `shell`/`screencap` ผ่าน raw socket ทดสอบกับ MuMu ADB 1.0.41 (36.0.0) ที่รันอยู่บนเครื่องนี้

## 5. Reproduce

```powershell
# legacy CLI (ต้องมี MuMu instance 0 รันอยู่)
cd D:\project\hail-hydra-cpp
python tools\legacy_bench.py vision
python tools\legacy_bench.py ocr
python tools\legacy_bench.py transport --serial 127.0.0.1:16384
```

หมายเหตุ: `screenshots\` ของโปรเจกต์เดิมมีภาพจริงอยู่แล้ว ใช้เป็นแหล่ง `--source` ได้
โดยไม่ต้องแก้ไฟล์ใด ๆ ใน `D:\project\hail-hydra`
