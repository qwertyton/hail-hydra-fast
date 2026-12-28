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
