# Hail Hydra C++

พอร์ตโปรเจกต์ **Hail Hydra** (บอท Ragnarok: The New World บน MuMu Player ผ่าน ADB + OpenCV
template matching) จาก Python/Tkinter เป็น **C++20 native ทั้งโปรเจกต์** — CLI, บอท engine,
GUI (Dear ImGui + Win32 + D3D11), OCR และ Harvest mode

> สเปกฉบับเต็มอยู่ที่ [`SPEC.md`](SPEC.md) — โปรเจกต์อ้างอิง (อ่านอย่างเดียว) อยู่ที่
> `D:\project\hail-hydra`

## สถานะปัจจุบัน

| เฟส | สถานะ |
|---|---|
| Phase 0 — โครง repo, toolchain, build เปล่า, tests, assets, baseline | เสร็จ |
| Phase 1 — core + device + vision | เสร็จ (unit + golden + fake ADB server ผ่าน) |
| Phase 2 — CLI (`info/launch/shot/tap/swipe/key/apps/start/pick/find/accounts/state/reset-state/clean`) + prune + ROI picker | เสร็จ (`run`/`switch`/`harvest-worker` รอ Phase 3/4) |
| Phase 3 — automation engine | กำลังดำเนินการ: OCR (PowerShell default + WinRT tested) เสร็จแล้ว; engine/handlers ต่อไป |
| Phase 4 — harvest | ยังไม่เริ่ม |
| Phase 5 — GUI | ยังไม่เริ่ม |
| Phase 6 — จูนความเร็ว | ยังไม่เริ่ม |
| Phase 7 — packaging | ยังไม่เริ่ม |

## Build (Windows 10/11 x64)

### 1. เตรียม toolchain

```powershell
powershell -ExecutionPolicy Bypass -File scripts\bootstrap.ps1
```

- ถ้ารันในเชลล์ **Administrator**: ติดตั้ง Visual Studio Build Tools 2022 (`VCTools` +
  Windows 11 SDK + CMake), Git และ vcpkg ที่ `C:\vcpkg`
- ถ้ารันในเชลล์ **ผู้ใช้ทั่วไป (ไม่ elevated)**: `bootstrap.ps1` จะติดตั้ง toolchain แบบ
  portable ไว้ใน `D:\tools` (MSVC + Windows SDK ผ่าน `msvc-kit`, CMake, Ninja, vcpkg) โดย
  ไม่ต้องใช้สิทธิ์ Administrator — ดู [`docs/parity-deviations.md`](docs/parity-deviations.md)
- รันซ้ำได้ (idempotent) — ข้ามของที่ติดตั้งแล้ว

### 2. Build + test

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Test
```

หรือใช้ preset ตรง ๆ (ต้องมี `VCPKG_ROOT` และ environment ของ MSVC/CMake/Ninja):

```powershell
cmake --preset windows-x64-release
cmake --build --preset windows-x64-release
ctest --preset windows-x64-release
```

### 3. คัดลอก assets เข้า `dist\`

```powershell
powershell -ExecutionPolicy Bypass -File scripts\sync-assets.ps1
```

คัดลอก `templates\**`, `assets\**`, `modes\harvest\templates\**`, `modes\harvest\config.json`,
`bot\ocr.ps1`, `accounts.example.*`, `README.md`, `Run-Hail-Hydra.bat` จากโปรเจกต์เดิมเข้า
`dist\` และสร้าง `dist\config.json` จากค่าเริ่มต้น **ไม่คัดลอกข้อมูลส่วนตัว/รันไทม์**
(`accounts.txt`, `accounts.json`, `state.json`, logs, screenshots, status/pid/flag)

## โครงสร้าง repo

```
CMakeLists.txt / CMakePresets.json / vcpkg.json
cmake/                  helper: version, compiler flags, copy assets
scripts/                bootstrap.ps1, build.ps1, sync-assets.ps1 (package.ps1 ใน Phase 7)
src/core/               paths, config, state, accounts, logging, utf8/json, time
src/device/             adb_client (socket), adb_process, mumu_device, foreground
src/vision/             vision, template, match, matcher, annotate
src/bot/                engine, constants, handlers\*
src/ocr/                winrt_ocr, ocr_fallback, text normalize
src/harvest/            logic, settings, items, paths, ipc, worker, pick
src/cli/                main_cli.cpp -> hail-hydra.exe
src/gui/                main_gui.cpp -> hail-hydra-gui.exe
tests/                  doctest + CTest
docs/                   baseline.md, parity-deviations.md
dist/                   (gitignored) ผล build + ข้อมูลรัน
```

## หลักการ

- **Phase 0–5 = faithful port**: ค่าเริ่มต้นต้องเหมือน Python เป๊ะ (`adb_transport = "process"`,
  `ocr_backend = "powershell"`, `match_threads = 1`, `foreground_cache_ms = 0`) และห้าม
  optimize/แก้ logic ก่อน parity ผ่าน — รายละเอียดใน `SPEC.md` §1.4
- ไฟล์รันไทม์ (`config.json`, `accounts.*`, `state.json`, `templates\*`, `modes\harvest\*`)
  ใช้ร่วมกับเวอร์ชัน Python ได้ (ห้ามรันพร้อมกัน)
- ทุกความต่างจาก Python ที่เลี่ยงไม่ได้บันทึกใน [`docs/parity-deviations.md`](docs/parity-deviations.md)
