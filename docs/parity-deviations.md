# Parity deviations from the Python reference

ทุกจุดที่ C++ ต่างจาก `D:\project\hail-hydra` (Python) บันทึกไว้ที่นี่พร้อมเหตุผล
ตาม `SPEC.md` §1.4

## Behavioural deviations (runtime)

| # | จุด | Python | C++ | เหตุผล | สถานะ |
|---|---|---|---|---|---|
| 1 | `hail-hydra pick` ไม่มี `--roi` | ใช้ `cv2.selectROI` (OpenCV highgui) | หน้าต่างเลือก ROI แบบ Win32 แบบง่ายใน exe เดียวกัน; ถ้าไม่มีหน้าจอ interactive → error บอกให้ใช้ `--roi` | ไม่ link `opencv_highgui` ตาม SPEC §6.2 | วางแผน (Phase 2) |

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
