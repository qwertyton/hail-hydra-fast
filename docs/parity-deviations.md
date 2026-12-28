# Parity deviations from the Python reference

ทุกจุดที่ C++ ต่างจาก `D:\project\hail-hydra` (Python) บันทึกไว้ที่นี่พร้อมเหตุผล
ตาม `SPEC.md` §1.4

## Behavioural deviations (runtime)

| # | จุด | Python | C++ | เหตุผล | สถานะ |
|---|---|---|---|---|---|
| 1 | `hail-hydra pick` ไม่มี `--roi` | ใช้ `cv2.selectROI` (OpenCV highgui) | หน้าต่างเลือก ROI แบบ Win32 แบบง่ายใน exe เดียวกัน; ถ้าไม่มีหน้าจอ interactive → error บอกให้ใช้ `--roi` | ไม่ link `opencv_highgui` ตาม SPEC §6.2 | วางแผน (Phase 2) |
| 2 | `hail-hydra harvest-pick` (พอร์ต `modes/harvest/pick.py`) | รันแยกด้วย `python -m modes.harvest.pick NAME [--instance N] [--source PATH] [--roi x y w h]` | คำสั่งใหม่ `hail-hydra harvest-pick ...` และใช้ Win32 picker ตัวเดียวกับ `pick` (`src/cli/roi_picker.cpp`) | ไม่มี `cv2.selectROI`/highgui; ต้องมีทางเรียกใช้จาก exe เดียว; ถ้าไม่มีหน้าจอ interactive → error บอกให้ใช้ `--roi`; parse `--roi` ผิดพิมพ์ข้อความแทน traceback | ทำแล้ว (Phase 4) |
| 3 | `harvest-worker` exception log | `log.exception("harvest worker ล้มเหลว")` พิมพ์ traceback ต่อท้าย | พิมพ์ ERROR บรรทัดเดียว `harvest worker ล้มเหลว: <what>` | `core::Logger` ไม่มี stack trace; ข้อความ/level/ชื่อ logger เดิม | ทำแล้ว (Phase 4) |
| 4 | `HarvestValueError` / `HarvestFileNotFound` | Python `ValueError` / `FileNotFoundError` | C++ `HarvestValueError` (สืบทอด `std::invalid_argument`) / `HarvestFileNotFound` (สืบทอด `std::runtime_error`) | คงการแยกชนิด exception เพื่อให้ worker map เป็น exit code 1/2 เหมือน Python | ทำแล้ว (Phase 4) |

## Python quirks preserved in Phase 4 (intentionally NOT fixed)

ตาม SPEC §1.4 ห้ามแก้บั๊กของ Python ระหว่างพอร์ต รายการต่อไปนี้พอร์ตตรงตามพฤติกรรมเดิม:

1. `HarvestBot._emit()` เรียก `status_cb(payload)` แบบ positional dict แต่ `worker.py` ส่ง
   `status_cb=status.update` ซึ่ง `_StatusWriter.update(self, **changes)` รับเฉพาะ keyword args
   → raise `TypeError` และถูก `except Exception: pass` ใน `_emit` กลืนทิ้ง
   ดังนั้น event `selecting`/`harvesting`/`navigating`/`stopping` จาก harvest loop
   **ไม่ถูกเขียนลง `status.json`** ใน worker (มีเฉพาะ state จาก worker โดยตรง: starting → connecting →
   running → stopped/error + heartbeat/updated_at + final cycles) — C++ จำลองด้วย callback ที่ throw
   จาก `_emit` เช่นกัน; ส่วน unit test ของ `HarvestBot` ยังได้รับ payload ผ่าน callback ปกติเหมือน `test_harvest_mode.py`
2. `harvest-worker --config PATH`: ใช้ `HarvestPaths.under(Path(PATH).parent)` แล้วอ่าน
   `<parent>/config.json` (ไม่ใช้ชื่อไฟล์ `PATH` ตรง ๆ) และเขียน `status.json`/`worker.pid`/`stop.flag`
   ใน `<parent>` เดียวกัน
3. `--max-cycles N` โดยไม่ใส่ `--continuous` จะบังคับ `continuous = False` เสมอ (แม้ config เดิมเป็น true);
   ถ้าใส่ `--continuous` ด้วยจะกลายเป็น true
4. `setup_logging(paths)` ไม่ได้ใช้ `paths` — path ของ log มาจาก `Config.load().logs_path` ของ app root
   (`logs/harvest_YYYYMMDD.log`) เสมอ แม้ระบุ `--config` ไปที่อื่น
5. `HarvestBot._load_state`/`_save_state` เป็น no-op (ไม่แตะ `state.json` ของ quest/farm)
6. `HarvestConfig.from_dict`: `nav_templates.tab/start` ที่ไม่ใช่ dict (และไม่ใช่ null) จะถูกแทนที่ด้วย
   สตริง; ค่าใน `stop_templates` เก็บตาม `str(x)` เดิม (มีช่องว่างหน้า/หลังได้) โดยกรองด้วย `str(x).strip()`

## Build / environment deviations

| # | จุด | SPEC | ที่ทำจริง | เหตุผล |
|---|---|---|---|---|
| B1 | `scripts\bootstrap.ps1` | ติดตั้ง VS Build Tools 2022 + Windows 11 SDK + CMake + Git + vcpkg (`C:\vcpkg`) | ถ้า elevated: ทำตาม SPEC ทุกอย่าง; ถ้าไม่ elevated: portable user-mode toolchain ใน `D:\tools` (msvc-kit → MSVC 14.44 + Windows SDK 10.0.26100, CMake/Ninja portable, vcpkg) | เครื่อง dev ที่รันอยู่ไม่มีสิทธิ์ Administrator; ยังใช้ MSVC v143 (cl 19.44), Windows SDK 10.0.26100, `/MT`, C++20 เหมือนกัน |
| B2 | vcpkg location | `C:\vcpkg` | `C:\vcpkg` (elevated) หรือ `D:\tools\vcpkg` (portable), ตั้งผ่าน `VCPKG_ROOT` | C:\ root เขียนไม่ได้ถ้าไม่ elevated |
| B3 | imgui vcpkg feature | `d3d11-binding` | `dx11-binding` | ชื่อ feature จริงใน vcpkg port `imgui` คือ `dx11-binding` (เนื้อหาคือ `imgui_impl_dx11`) |
| B4 | CMake generator | Ninja หรือ VS generator | Ninja (ทั้ง elevated และ portable) | ใช้ได้ทั้ง VS Build Tools และ portable MSVC |
| B5 | vcpkg `opencv4` features | `core,imgproc,imgcodecs` | `default-features: false` + features `jpeg,png` | ใน vcpkg port `opencv4` โมดูล `core`, `imgproc`, `imgcodecs` ถูก build เป็นฐานอยู่แล้วและไม่ใช่ชื่อ feature — feature มีไว้เปิดโมดูลเสริม/codec (`jpeg`, `png` ต้องเปิดเพื่อให้ `imread/imwrite` อ่าน PNG/JPEG ได้) |
| B6 | OpenCV version ที่ใช้เทียบ golden | ไม่ระบุ | vcpkg OpenCV 4.14.0 vs `cv2` 5.0.0 ในโปรเจกต์ Python | golden test ใช้ score tolerance 2e-4 (ค่าเริ่มต้นใน SPEC §8 คือ ±1e-4) เพราะ gray template คะแนนต่ำ (`popup_close` เต็มจอ) ต่างกัน ~1.04e-4 จากความต่างเวอร์ชัน OpenCV; x/y/w/h และลำดับ match ตรงทุกตัว |

## Verification notes (Phase 1)

- `Vision::load` ตรวจ template เป็นภาพ 1 ช่องสัญญาณด้วย `cv::Mat::channels() == 1` (ไม่ใช้ `dims == 2` เพราะ `cv::Mat` 2D ทุกภาพมี `dims == 2` แม้มี 4 channels)
- `AdbClient` (socket) implement และเทสต์กับ fake TCP server แล้ว แต่ค่าเริ่มต้น `adb_transport` ยังเป็น `"process"` ตาม SPEC §1.4
- `MumuDevice::connect/reconnect` ยังใช้ `adb.exe` (process) เหมือน Python ในทุก transport mode; socket mode ใช้กับ `shell`/`exec:screencap` เท่านั้น (คำสั่งอื่น fallback ไป `adb.exe`)
- OCR (`src/ocr/ocr.cpp`): `ocr_backend = "powershell"` เป็นค่าเริ่มต้น (เหมือน Python: spawn `powershell.exe -File bot/ocr.ps1`); `winrt`/`auto` ใช้ Windows.Media.Ocr ในโปรเซสผ่าน C++/WinRT และ fallback ไป PowerShell เมื่อสร้าง engine ไม่ได้/error — เทสต์ `test_ocr.cpp` ยืนยันว่า WinRT ให้ผลตรงกับ PowerShell ทุกบรรทัด (ข้อความ + x/y/w/h) บน `tests/fixtures/screenshots/login_state.png` (ปัดเศษแบบ nearest-even เหมือน `[Math]::Round`)
- `OcrEngine` ใช้ path ของ `ocr.ps1` เป็น `<exe dir>\bot\ocr.ps1` (ตรงกับ `dist\bot\ocr.ps1`) ไม่มี fallback ไป `_MEIPASS` แบบ PyInstaller
