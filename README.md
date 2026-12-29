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
| Phase 2 — CLI (`info/launch/shot/tap/swipe/key/apps/start/pick/find/accounts/state/reset-state/clean`) + prune + ROI picker | เสร็จ |
| Phase 3 — automation engine | เสร็จ (engine/handlers ครบ + OCR WinRT/PowerShell + replay/order tests) |
| Phase 4 — harvest | เสร็จ (worker/IPC/logic/pick + tests) |
| Phase 5 — GUI | เสร็จ (ImGui D3D11 5 แท็บ, workers) — **ไม่มี preview ภาพหน้าจอแล้ว** เพื่อลดทรัพยากรต่อหน้าต่าง |
| Phase 6 — จูนความเร็ว | **เสร็จ** — auto socket ADB, batch matching + frame cache + preload, WinRT OCR default, foreground cache (พร้อมเปิด), `bench` + [`docs/phase6.md`](docs/phase6.md) |
| Phase 7 — packaging | **เสร็จ** — `scripts\package.ps1` → `dist\hail-hydra-cpp-windows-x64.zip` (393 ไฟล์ ~7.1 MB, ตรวจไม่พบไฟล์ข้อมูลส่วนตัว/secrets, ทดสอบ unzip แล้วรันได้) |
| Phase 8 — in-app update | **เสร็จ** — ปุ่มอัปเดตใน GUI ดึง GitHub Releases, ตรวจ SHA-256, สำรอง/rollback, เก็บข้อมูลผู้ใช้ครบ และรีสตาร์ทเอง (เวอร์ชัน `1.1.0`) |

### Phase 6 defaults / ผลลัพธ์สรุป

ค่าเริ่มต้นหลัง Phase 6 (SPEC §5): `adb_transport = "auto"` (socket → fallback `adb.exe`),
`match_threads = 0` (auto = `min(8, hw_threads)` workers; `1` = legacy serial/no cache/no preload),
`ocr_backend = "auto"` (WinRT → PowerShell fallback), `foreground_cache_ms = 0` (ปิด).
ค่า legacy (`"process"`, `match_threads=1`, `"powershell"`) ยังใช้ได้ครบและให้พฤติกรรมเหมือน Python

ผลวัดหลัก (รายละเอียด/ตารางเต็มใน [`docs/phase6.md`](docs/phase6.md),
ข้อมูลดิบใน [`docs/phase6-bench.json`](docs/phase6-bench.json)):
- OCR `login_state.png`: WinRT **25.4 ms** median (p95 29.3) vs PowerShell 1681 ms → ผ่านเป้า ≤ 300 ms
  (legacy baseline 2.56 s; ผลตรงกันทุกบรรทัด)
- Vision batch `find_any` (7 templates, ไม่มี match): **30.8 ms** vs serial 67.3 ms (**2.18×**);
  frame cache repeat hit **0.017 ms**; single gray full-screen `popup_close` 62 ms
- ADB transport: รอบวัด Phase 6 ไม่มี MuMu/อุปกรณ์ต่ออยู่จึงยืนยัน live ไม่ได้; proxy
  `host:devices` socket median 0.35 ms vs spawn 33.6 ms และ baseline อุปกรณ์จริง
  `shell echo hi` = 13.3 vs 67.4 ms (19.7%); `screencap` device-bound −11.5% (ยังไม่ถึงเป้า 30%)
- CLI startup (C++ exe) ~12 ms vs legacy exe ~351 ms; `find --source` ~76 ms vs legacy ~349 ms
- Tests: **131 test cases / 2558 assertions ผ่านทั้งหมด** รวม parity legacy vs optimized
  บน golden fixtures และ ADB socket/auto/process tests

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

### 4. Package Release zip

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package.ps1
```

build Release → `sync-assets.ps1` (สร้าง `dist\config.json` ค่าเริ่มต้นใหม่พร้อมคีย์ปรับจูน) →
ประกอบโฟลเดอร์สะอาด `dist\package\hail-hydra\` → `dist\hail-hydra-cpp-windows-x64.zip`
(zip มีโฟลเดอร์ `hail-hydra\` อยู่ข้างใน แตกแล้วดับเบิลคลิก `Run-Hail-Hydra.bat`
หรือรัน `hail-hydra-gui.exe` / `hail-hydra.exe`) — ไม่มี `accounts.txt`, `accounts.json`,
`state.json`, `logs\`, `screenshots\`, `status.json`, `worker.pid`, `stop.flag` อยู่ในแพ็กเกจ

`package.ps1` ยังสร้าง `dist\update.json` (version/tag, SHA-256 และขนาดของ zip) และใส่
`hail-hydra-updater.exe` (ตัวช่วยสลับไฟล์) ไว้ใน zip ด้วย — ทั้ง zip และ `update.json`
ต้องอัปโหลดคู่กันทุก release เพื่อให้ปุ่มอัปเดตในโปรแกรมทำงาน

### 5. เผยแพร่ release (สำหรับผู้ดูแล)

```powershell
powershell -ExecutionPolicy Bypass -File scripts\publish-release.ps1 -Notes "สรุปการเปลี่ยนแปลง"
```

ต้องมี GitHub CLI (`gh`) และล็อกอินแล้ว (`gh auth login`) สคริปต์จะตรวจว่าโค้ดถูก commit/push
ครบ, build + package, สร้าง draft release พร้อม zip และ `update.json`, แล้วจึง publish
(release จะยังไม่โผล่เป็น latest จนกว่า asset ทั้งสองจะอัปโหลดเสร็จ)

ถ้าไม่มี `gh` ให้ build + `scripts\package.ps1` เอง แล้วสร้าง GitHub Release (tag `v<version>`)
แบบ draft และอัปโหลดทั้ง `dist\hail-hydra-cpp-windows-x64.zip` และ `dist\update.json`
เข้า release เดียวกันก่อนกด Publish — ต้องเป็น release ล่าสุดที่ไม่ใช่ draft/prerelease

ขั้นตอนปล่อยเวอร์ชันใหม่:

1. แก้เลขเวอร์ชันที่ `cmake\Version.cmake` (เป็นแหล่งความจริงเดียว; ฝังใน exe และ `update.json`)
2. commit + push ขึ้น `master`
3. รัน `scripts\publish-release.ps1 -Notes "..."` (เลข tag จะเป็น `v<version>` อัตโนมัติ)

การ push โค้ดเฉย ๆ ไม่ทำให้ผู้ใช้ได้รับอัปเดต — ต้อง publish release ทุกครั้ง
และห้ามใช้ tag/เวอร์ชันซ้ำ

## อัปเดตในโปรแกรม (In-app update)

- ส่วนหัวของ GUI แสดงเวอร์ชันปัจจุบันและปุ่ม **ตรวจสอบอัปเดต / อัปเดต vX.Y.Z**
  (แท็บ **เครื่องมือ → อัปเดตโปรแกรม** มีปุ่มและความคืบหน้าเช่นกัน)
- โปรแกรมเช็ก `releases/latest/download/update.json` เงียบ ๆ ตอนเปิดและทุก 6 ชั่วโมง
  (ไม่ติดตั้งเองจนกว่าผู้ใช้จะกดยืนยัน)
- เมื่อยืนยัน: ดาวน์โหลด zip จาก GitHub Releases → ตรวจขนาด + SHA-256 → ตรวจรายการไฟล์ใน zip
  → แตกไปที่ `%LOCALAPPDATA%\HailHydra\updates\<install-key>\` → หยุดบอท/harvest →
  `hail-hydra-updater.exe` (รันจาก staging) สลับไฟล์พร้อมสำรองเดิมไว้ที่
  `%LOCALAPPDATA%\HailHydra\backups\<install-key>\<เวลา>\` แล้วเปิด GUI ใหม่
  ถ้าขั้นตอนใดล้มเหลวจะ rollback ไฟล์เดิมและเปิดเวอร์ชันเดิมกลับมา
- **ข้อมูลผู้ใช้ไม่ถูกแตะ**: `config.json`, `accounts.txt`, `accounts.json`, `state.json`,
  `modes\harvest\config.json`, `logs\`, `screenshots\`, `status.json`, `worker.pid`,
  `stop.flag` และไฟล์อื่นนอกแพ็กเกจ คีย์ config ใหม่ใช้ค่า default อัตโนมัติ
  ส่วน `templates\`, `assets\`, `bot\ocr.ps1`, exe และเอกสารจะอัปเดตตามแพ็กเกจ
  (template ที่แก้เองจะถูกเขียนทับ แต่มีสำเนาเดิมใน backup)
- อัปเดตเฉพาะโฟลเดอร์ที่กำลังรันอยู่ — หลาย instance ที่แยกโฟลเดอร์กันต้องกดอัปเดตแต่ละหน้าต่าง
- ผู้ใช้เวอร์ชัน `1.0.0` (ก่อนมีปุ่มอัปเดต) ต้องติดตั้งเวอร์ชัน `1.1.0` ด้วยมือหนึ่งครั้ง
  หลังจากนั้นจึงอัปเดตในแอปได้ตลอด
- ไม่มี code signing: HTTPS + SHA-256 ป้องกันไฟล์เสีย/ถูกแก้ระหว่างดาวน์โหลด แต่ไม่ได้ป้องกัน
  กรณีบัญชี GitHub ถูกยึด

## เปิดหลาย instance (แยกโฟลเดอร์เอง)

Hail Hydra ไม่ได้แยก data dir ให้เอง — แต่ละ instance ให้ใช้ **โฟลเดอร์ของตัวเอง** (คัดลอกโฟลเดอร์ `hail-hydra` ที่แตกจาก zip แยกกัน เช่น `hail-hydra-0`, `hail-hydra-1`, ...) แล้วแก้ `config.json` ในแต่ละโฟลเดอร์:

```json
{
  "instance": 0,            // MuMu instance ของจอนี้ (0, 1, 2, 3, ...)
  "adb_port": null,         // null = หาเองจาก MuMuManager
  "match_threads": 2,       // แนะนำ 2 สำหรับ 4 จอขึ้นไป (1 = เบาที่สุด, 0 = auto 8 เธรด)
  "foreground_cache_ms": 0
}
```

- แต่ละโฟลเดอร์มี `accounts.txt`, `state.json`, `logs\`, `screenshots\`, `modes\harvest\` แยกอิสระ
- เปิด `hail-hydra-gui.exe` (หรือ `Run-Hail-Hydra.bat`) ในแต่ละโฟลเดอร์ — ชื่อหน้าต่างแสดง `Hail Hydra - Instance N` ตามค่า `instance` ใน `config.json`
- แท็บของ GUI เป็น 2 ชั้น: แถวบน **Quest | Harvest**; ข้างในแต่ละโหมดมีแถวย่อย **Quest/Harvest | บัญชี | ตั้งค่า | เครื่องมือ**
  - โหมด Quest = บอทเดินเควส (ใช้ `config.json` ของโฟลเดอร์นั้น)
  - โหมด Harvest = harvest worker แยกโปรเซส/คอนฟิก (`modes\harvest\config.json`) ทำงานอิสระจาก Quest
  - แต่ละโหมดจำแท็บย่อยล่าสุดของตัวเอง; ไม่มีโหมด `farm` แล้ว (CLI `run --task quest` อย่างเดียว)
- GUI ไม่มี preview ภาพหน้าจอแล้ว (ลด RAM/GPU/CPU ต่อหน้าต่าง); ใช้ปุ่ม "แคปหน้าจอ" ในแท็บเครื่องมือเพื่อบันทึกไฟล์ภาพ
- OpenCV ภายในถูกตั้งเป็น single-thread (`cv::setNumThreads(1)`) ดังนั้นจำนวนเธรด match ต่อโปรเซส = `match_threads` เท่านั้น; หน้าต่างที่ minimize จะหยุด render
- คำแนะนำสำหรับ 4+ จอ: `match_threads = 2` ต่อจอ (รวม ~8 เธรด match บน CPU 12 เธรด) และตั้ง MuMu แต่ละจอ ~2 cores / 2–3 GB / 30 FPS

## โครงสร้าง repo

```
CMakeLists.txt / CMakePresets.json / vcpkg.json
cmake/                  helper: version, compiler flags, copy assets
scripts/                bootstrap.ps1, build.ps1, sync-assets.ps1, package.ps1, publish-release.ps1
src/core/               paths, config, state, accounts, logging, utf8/json, time, update (HTTP/SHA-256/zip/rules)
src/device/             adb_client (socket), adb_process, mumu_device, foreground
src/vision/             vision, template, match, matcher, annotate
src/bot/                engine, constants, handlers\*
src/ocr/                winrt_ocr, ocr_fallback, text normalize
src/harvest/            logic, settings, items, paths, ipc, worker, pick
src/cli/                main_cli.cpp -> hail-hydra.exe
src/gui/                main_gui.cpp -> hail-hydra-gui.exe, gui_updater.* (in-app update)
src/updater/            main_updater.cpp -> hail-hydra-updater.exe (apply helper)
tests/                  doctest + CTest
docs/                   baseline.md, phase6.md, phase6-bench.json, parity-deviations.md
dist/                   (gitignored) ผล build + ข้อมูลรัน
```

## หลักการ

- **Phase 0–5 = faithful port**: ระหว่างพอร์ตใช้ค่า legacy (`adb_transport = "process"`,
  `ocr_backend = "powershell"`, `match_threads = 1`, `foreground_cache_ms = 0`) และห้าม
  optimize/แก้ logic ก่อน parity ผ่าน — รายละเอียดใน `SPEC.md` §1.4
- **Phase 6 = performance tuning**: ค่าเริ่มต้นเปลี่ยนเป็น target defaults (`auto`/`auto`/`0`/`0`)
  โดยทุกอย่างยังย้อนกลับได้ด้วยคีย์ config และผ่าน parity/replay tests;
  CLI `hail-hydra.exe bench [--runs N] [--json]` สำหรับวัดผล (dev-only)
- ไฟล์รันไทม์ (`config.json`, `accounts.*`, `state.json`, `templates\*`, `modes\harvest\*`)
  ใช้ร่วมกับเวอร์ชัน Python ได้ (ห้ามรันพร้อมกัน)
- ทุกความต่างจาก Python ที่เลี่ยงไม่ได้บันทึกใน [`docs/parity-deviations.md`](docs/parity-deviations.md)
