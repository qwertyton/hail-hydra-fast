# Hail Hydra C++ — Specification

สถานะ: ฉบับร่างเพื่อยืนยันก่อนเริ่ม Phase 0
เป้าหมายปลายทาง: `D:\project\hail-hydra-cpp\SPEC.md`
โปรเจกต์อ้างอิง (อ่านอย่างเดียว): `D:\project\hail-hydra` (Python, ~8,000 บรรทัด, template 302 ไฟล์)

---

## 1. ภาพรวม

พอร์ตโปรเจกต์ Hail Hydra (บอท Ragnarok: The New World บน MuMu Player ผ่าน ADB + OpenCV
template matching) จาก Python/Tkinter/PyInstaller เป็น **C++20 native ทั้งโปรเจกต์**
ประกอบด้วย CLI, บอท engine, GUI, OCR, และ Harvest mode

### 1.1 เป้าหมาย
- **ลด latency** ของลูปบอทและการตอบสนองต่อหน้าจอ (เหตุผลหลัก)
  - ตัดการ spawn `adb.exe` ต่อคำสั่ง → ต่อ ADB server ผ่าน TCP ตรง
  - ลด copy ภาพ (BGRA → `cv::Mat` ตรง ๆ)
  - สแกนหลาย template พร้อมกันแบบมีลำดับความสำคัญ + cache ผลต่อเฟรม
  - OCR ในโปรเซส через Windows.Media.Ocr (ไม่ spawn PowerShell)
- **ไฟล์รันไทม์เข้ากันได้**: ใช้ `config.json`, `accounts.txt/.json`, `state.json`,
  `templates\*.png` + sidecar `.json`, `modes\harvest\*` ชุดเดียวกับเวอร์ชัน Python ได้
  (สลับรันได้ แต่ห้ามรันพร้อมกัน)
- **พฤติกรรมตรงกับ Python**: ลำดับ handler, เงื่อนไข, พิกัด, ค่า threshold, การ guard เวลา
  ต้องเหมือนเดิมทุกประการในโหมดค่าเริ่มต้น
- **native exe**: เปิดเร็ว ไม่มี runtime Python, แจกเป็น zip เดียว

### 1.2 ไม่ใช่เป้าหมาย
- ไม่เพิ่มฟีเจอร์เกมใหม่ / ไม่แก้ logic การเล่นเกม
- ไม่แก้โปรเจกต์ Python เดิม `D:\project\hail-hydra`
- ไม่รองรับ OS อื่นนอกจาก Windows 10/11 x64
- ไม่ทำ code signing (อาจมีภายหลัง); auto-update ผ่าน GitHub Releases เพิ่มภายหลังใน Phase 8

### 1.3 ข้อสรุปที่ล็อกแล้ว
| หัวข้อ | ข้อสรุป |
|---|---|
| ขอบเขต | ทั้งโปรเจกต์: บอท + CLI + GUI + Harvest |
| ที่ตั้ง | repo ใหม่ `D:\project\hail-hydra-cpp` (แยกจากของเดิม) |
| ภาษา/บิลด์ | C++20, MSVC v143, CMake ≥ 3.25 + CMakePresets, vcpkg manifest mode |
| ไลบรารี | OpenCV C++ (`core`, `imgproc`, `imgcodecs`), nlohmann/json, Dear ImGui (Win32 + D3D11), C++/WinRT (Windows.Media.Ocr), doctest, spdlog (ไม่บังคับ) |
| GUI | Dear ImGui + Win32 + D3D11, ฟอนต์ไทย (Leelawadee UI / Tahoma) + `GetGlyphRangesThai()` |
| Transport | ADB server protocol ผ่าน Winsock เป็นค่าเริ่มต้น + fallback `adb.exe` |
| Toolchain | ติดตั้งผ่านอินเทอร์เน็ตได้ (VS Build Tools 2022 + Windows 11 SDK + CMake + Git + vcpkg) |
| Baseline | วัด wall-clock จาก exe เดิม (`hail-hydra.exe`, `hail-hydra-gui.exe`) + microbench ฝั่ง C++ |
| Assets | คัดลอกจากโปรเจกต์เดิมตอน build/package ผ่าน `scripts\sync-assets.ps1` |

### 1.4 หลักการ: "logic เหมือนก่อน จูนทีหลัง"
การแยกระหว่าง **พอร์ตให้ตรง** (Phase 0–5) กับ **จูนความเร็ว** (Phase 6) เป็นข้อบังคับ:

- **Phase 0–5 = faithful port เท่านั้น** — ห้ามเพิ่ม optimization หรือเปลี่ยนกลไกที่มีผลต่อพฤติกรรม
  - ค่าเริ่มต้นระหว่างพอร์ตต้องเป็นแบบเดียวกับ Python เป๊ะ:
    `adb_transport = "process"` (spawn `adb.exe` เหมือนเดิม), `ocr_backend = "powershell"` (ใช้ `ocr.ps1` เหมือนเดิม),
    `match_threads = 1` (สแกนทีละตัวตามลำดับเดิม, ไม่มี batch ขนาน), `foreground_cache_ms = 0` (เช็คทุกครั้งเหมือนเดิม)
  - โค้ดของ transport/ocr/matching แบบใหม่ (socket, WinRT, thread pool, cache) **เขียนและเทสต์ไว้ได้** แต่ต้องอยู่หลังคีย์ config และ **ปิดเป็นค่าเริ่มต้น** จนถึง Phase 6
  - ทุกจุดที่เลี่ยงไม่ได้ให้ต่างจาก Python (เช่น `pick` ต้องมี ROI picker เองเพราะไม่มี highgui) ต้องบันทึกไว้ใน `docs\parity-deviations.md` พร้อมเหตุผล
  - ห้ามลบ/ยุบ handler, ห้าม reorder, ห้ามปรับ threshold/เวลา/พิกัด, ห้าม "แก้บั๊ก" ของ Python ระหว่างพอร์ต — ถ้าเจอสิ่งที่น่าสงสัยให้จดไว้แล้วถามก่อน
- **Phase 6 = จูน** — เปลี่ยนค่าเริ่มต้นทีละอย่าง (transport → matching → cache → ocr) โดยแต่ละอย่างต้อง:
  1. วัดผลก่อน/หลังด้วย microbench + baseline เทียบ exe เดิม
  2. ผ่าน parity test / replay ซ้ำ (ผลการตัดสินใจต้องไม่เปลี่ยน)
  3. ย้อนกลับได้ด้วยคีย์ config (legacy behavior ยังเรียกได้)
- เกณฑ์ผ่านของ Phase 0–5 คือ **พฤติกรรม/log/การตัดสินใจตรงกับ Python** ไม่ใช่ความเร็ว ส่วนเกณฑ์ความเร็วอยู่ใน Phase 6 (§7)

---

## 2. สถาปัตยกรรมและโครงสร้าง repo

```
D:\project\hail-hydra-cpp\
  CMakeLists.txt
  CMakePresets.json
  vcpkg.json
  .gitignore
  SPEC.md
  README.md
  cmake\                  helper (copy assets, flags, version)
  scripts\
    bootstrap.ps1         ติดตั้ง VS Build Tools 2022 + SDK + CMake + Git + vcpkg
    sync-assets.ps1       คัดลอก templates/assets/config ตัวอย่าง จากโปรเจกต์เดิมเข้า dist\
    package.ps1           build Release → dist\ → zip
  src\
    core\                 paths, config, state, accounts, logging, utf8/json, time utils
    device\               adb_client (socket), adb_process (fallback), mumu_device, win_process
    vision\               vision, template, match, matcher (thread pool), annotate
    bot\                  engine (RagnarokBot), constants, foreground, handlers\*.cpp
    ocr\                  winrt_ocr, ocr_fallback (powershell), text normalize
    harvest\              logic, settings, items, paths, ipc, worker, pick
    cli\                  main_cli.cpp → hail-hydra.exe
    gui\                  main_gui.cpp + app, tabs, widgets, d3d11, font, log_view → hail-hydra-gui.exe
  tests\                  doctest: unit, golden, replay, layout
  dist\                   (gitignore) ผล build + ข้อมูลรัน
```

### 2.1 Targets
| Target | ไฟล์ | หมายเหตุ |
|---|---|---|
| `hail-hydra.exe` | `src\cli\main_cli.cpp` | CLI ทุกคำสั่งของ `bot.py` + `harvest-worker` |
| `hail-hydra-gui.exe` | `src\gui\main_gui.cpp` | GUI เดสก์ท็อป (Win32, ไม่มี console) |
| `hail_hydra_core` | static lib | ทุกโมดูลยกเว้น GUI/CLI ใช้ร่วมและเทสต์ได้ |
| `hail_hydra_tests.exe` | `tests\` | CTest + doctest |

- C++20, `/utf-8`, `/permissive-`, `/W4`, warnings-as-errors ใน CI local
- static runtime (`/MT`) และ OpenCV แบบ static (vcpkg triplet `x64-windows-static`) เพื่อ exe พอร์ตได้
- ค่าเริ่มต้น resolution C++ = `ROOT = โฟลเดอร์ของ exe` (เหมือน `_app_root()` ของ Python)

---

## 3. โมดูล

### 3.1 core
- **paths**: `app_root()`, `config_path()`, `state_path()`, `accounts_txt_path()`, `accounts_json_path()`, `templates_path()`, `screenshots_path()`, `logs_path()`, `modes/harvest/`
- **config**: struct `Config` มีฟิลด์ตรงทุกคีย์ของ `config.json` ปัจจุบัน:
  `mumu_dir, instance, adb_port, package, server_name, server_tabs[], templates_dir, screenshots_dir, logs_dir, match_threshold, delay_min, delay_max, sleep_scale, check_interval, stuck_timeout, quest_click_point[2], quest_click_interval, dialogue_skip_point[2], screenshots_max_files, screenshots_max_age_days`
  - `load()`: ไม่มีไฟล์ → ค่าเริ่มต้น; ข้ามคีย์ที่ไม่รู้ (เหมือน Python); รองรับ UTF-8 BOM
  - `save()`: atomic (เขียน temp ในโฟลเดอร์เดียวกัน → `MoveFileEx` replace, retry 5 ครั้ง), คงคีย์อื่นในไฟล์เดิม, UTF-8 ไม่ escape, indent 2, ลงท้าย `\n`
  - `find_exe(mumu_dir, names)`: ลำดับ `nx_main`, `shell`, `nx_device\*\shell`, `*\shell`, แล้ว recursive fallback — ตรงกับ Python
  - path ใน config resolve เทียบ `ROOT`
- **state**: `state.json` ฟิลด์ `current_index`, `current_id`, `done_ids[]`, `trial_entered_ids[]`, `class2_pending`, `switch_phase`, `target_index`, `last_screen`, `updated_at` (`%Y-%m-%d %H:%M:%S`)
  - `load_state()` รวม default, `update_state(changes…)` = load→merge→save
- **accounts**: อ่าน/เขียน `accounts.txt` (`id,pass[,note]`, ข้าม `#`/บรรทัดว่าง, BOM, id ซ้ำ → `id#2`, เก็บ header comment ตอน save, atomic, ห้าม `,`/ขึ้นบรรทัดใหม่ใน id/pass) และ `accounts.json` (`{accounts:[{name,id,password,note}]}`)
  - `resolve_accounts_path()`: ระบุ > `accounts.txt` > `accounts.json`
  - `mask_secret()`: ตรงกับ Python
- **logging**: ไฟล์ `logs\bot_YYYYMMDD.log` (โหมด GUI/รันบอท) และ `logs\harvest_YYYYMMDD.log` (worker); รูปแบบ `YYYY-MM-DD HH:MM:SS LEVEL name message`; UTF-8; มี sink สำหรับ GUI (คิว thread-safe) และ console (UTF-8)
- **utf8/json**: helper อ่านไฟล์ UTF-8 (strip BOM), `nlohmann::json` alias, แปลง error เป็นข้อความไทยแบบเดียวกับ Python เท่าที่จำเป็น
- **ตัวเลข/เวลา**: `now_sec()` (steady_clock + wall clock เหมือน `time.time()`), RNG `mt19937` สำหรับ `sleep_human`/jitter

### 3.2 device
#### 3.2.1 `AdbClient` (transport แบบ socket — implement ใน Phase 1 แต่ค่าเริ่มต้นปิดจนถึง Phase 6)
> ระหว่างพอร์ต (Phase 0–5) ค่าเริ่มต้น `adb_transport = "process"` เพื่อให้ทุกคำสั่งเดินผ่าน `adb.exe` เหมือน Python เป๊ะ; socket จะถูกเทสต์แยกและสลับเป็นค่าเริ่มต้นใน Phase 6 หลังผ่าน parity + benchmark

- ต่อ `127.0.0.1:5037` (ค่าเริ่มต้น; รองรับ `ANDROID_ADB_SERVER_PORT` ถ้ามี) ด้วย Winsock
- คำสั่งที่ใช้:
  - `host:devices` → parse `serial\tstate`
  - `host:connect:<host>:<port>`, `host:disconnect:<host>:<port>`
  - `host:transport:<serial>` ตามด้วย service:
    - `shell:<command>` (อ่านจน EOF; จับ `exit` ไม่มีใน protocol ปกติ — ยอมรับ)
    - `shell,v2,raw:<command>` สำหรับคำสั่งที่ต้องการ exit code (ใช้ถ้า server รองรับ, fallback `shell:`)
    - `exec:screencap` (raw ดิบได้ BGRA; ต้องอ่านจน EOF) — ห้ามใช้ pty
  - ถ้า server ยังไม่รัน: พยายามสตาร์ท `adb.exe start-server` ครั้งเดียว (ผ่าน process) แล้วลองใหม่; ถ้ายังไม่ได้ → fallback process mode
- ทุก request/response มี timeout (default 30 วิ; screencap 25 วิ; tap 20 วิ) ด้วย `select()`/`SO_RCVTIMEO`; ยกเลิกได้เมื่อ stop
- Thread-safety: หนึ่ง connection ต่อหนึ่งคำสั่ง, ป้องกันการ serialize ด้วย mutex ภายใน (ทั้ง client ใช้ร่วมกันได้)
- ตรวจ error ชั่วคราวแบบเดียวกับ `_TRANSIENT_ADB_ERRORS`: `can't find service`, `device offline`, `device not found`, `error: closed`, `connection reset`, `broken pipe`, `protocol fault`, `no such device`, `cannot connect` → retry 3 ครั้ง,sleep 0.6*(n+1), reconnect (wait 5 วิ) ก่อนลองใหม่
- การอ่าน response: 4 hex length → `OKAY`/`FAIL` + payload

#### 3.2.2 `adb.exe` fallback (process mode)
- `CreateProcessW` + pipes, `CREATE_NO_WINDOW`, อ่าน stdout/stderr แบบ binary, timeout (kill process เมื่อครบ), decode UTF-8 แบบ lossy
- ใช้เมื่อ: config/bool override ปิด socket mode, socket ล้มเหลวต่อเนื่อง, หรือคำสั่งที่ไม่มีใน protocol (เช่น `adb pull`)

#### 3.2.3 `MumuDevice` — API ต้องครบเท่า `bot/device.py`
`manager(args…)` (spawn `MuMuManager.exe`), `instance_info()`, `all_instances()`, `launch(wait, timeout)`, `shutdown()`, `port()`, `adb_devices()`, `connect(wait)`, `reconnect(wait)`, `ensure()`, `adb(args…, timeout, binary)`, `shell(cmd, timeout)`, `tap`, `swipe`, `long_press`, `key`, `input_text` (escape ` `→`%s`, `'`→`'\''`), `clear_text`, `resolve_launcher_activity`, `start_app(pkg)`, `list_packages(third_party)`, `current_focus`, `foreground_package`, `wm_size`, `display_size`, `screenshot()`

- `screenshot()`: `exec-out screencap` raw → header 16 bytes `<IIII` (w,h,fmt,colorspace; fmt 1=RGBA_8888, 2=RGBX_8888, 5=BGRA_8888), ตรวจ 0<w,h≤4000 และความยาวข้อมูลพอ → สร้าง `cv::Mat` BGR (`cvtColor` ในที่); ถ้าพลาด → `screencap -p` → `cv::imdecode`; ถ้าพลาดอีก → เขียน `/sdcard/_bot_shot.png` + `pull` ลงไฟล์ temp → `cv::imread`
- `MuMuManager info -v` output: ตัดจาก `{` ตัวแรกถึง `}` ตัวสุดท้ายแล้ว parse JSON (รองรับ output ปนข้อความ)
- error เป็น exception `DeviceError` (สืบทอด `std::runtime_error`) ข้อความไทยเหมือน Python

#### 3.2.4 Foreground guard (ชั้นบอท ไม่ใช่ device)
- ทุกการแตะ/ปัด/พิมพ์ ต้องผ่านการเช็ค `foreground_package() == cfg.package` ก่อน
- เพิ่ม cache ได้ (ค่าเริ่มต้น **0 ms = ปิดก่อน**; เปิดใช้หลังวัดผลแล้วเท่านั้น) — ถ้าเปิด ต้อง invalidate ทันทีหลัง `start_app()` / `handle_return_to_login` / เปลี่ยนสถานะ

### 3.3 vision
- struct `Match { std::string name; double score; int x, y, w, h; center(); }`
- `Vision(templates_dir, threshold=0.82)`
  - `resolve(name)`: ลำดับ `Path(name)` → `<dir>/<name>` → `<dir>/<name>.png|.jpg|.jpeg|.bmp`
  - `exists`, `template_names()` (sorted stem), `threshold_for(name, override)`, `click_offset(name)`, `clear_cache()`
- sidecar `<template>.json` (อ่าน UTF-8 BOM ได้, parse พลาด → ค่าเริ่มต้นทั้งหมด):
  `mode` (`rgb`|`white_text`), `threshold`, `region` `[x1,y1,x2,y2]`, `click_offset` `[dx,dy]`, `mask_min` (180), `mask_spread` (40), `gray` (bool)
- การโหลด template (แคชต่อชื่อ; โหลดซ้ำ error เดิม):
  - `white_text`: ต้องมี alpha → ภาพ = `(alpha>127 ? 255 : 0)` เป็น 1 ช่อง
  - อื่น ๆ: ถ้ามี alpha และ alpha.min()<250 → `mask = alpha>127?255:0`; ใช้ `raw[:, :, :3]`
  - `gray && mode != white_text` → `cvtColor BGR2GRAY`, `mask = null`
  - ภาพโหลดด้วย `IMREAD_UNCHANGED`; ภาพ 1 ช่อง → `GRAY2BGR`
- `white_mask(img, mask_min, mask_spread)`: `min(B,G,R) > mask_min && (max-min) < mask_spread` → 255/0 (1 ช่อง)
- การ match (`_match_map`): crop region (clamp; ถ้า region นอกจอ/เล็กเกิน → ไม่พบ, ไม่ throw)
  - `white_text` → `matchTemplate(white_mask(crop), tpl.img, TM_CCOEFF_NORMED)`
  - `gray` → `matchTemplate(gray(crop), tpl.img, TM_CCOEFF_NORMED)`
  - `mask != null` → `matchTemplate(crop, tpl.img, TM_CCORR_NORMED, mask)`
  - อื่น ๆ → `matchTemplate(crop, tpl.img, TM_CCOEFF_NORMED)`
  - แทน NaN/Inf ด้วย 0 เหมือน `nan_to_num`
- `find(screen, name, threshold?, region?)`: threshold ที่ใช้ = arg > sidecar > global; `minMaxLoc`; `< thr` → `nullopt`
- `find_all(screen, name, threshold?, region?, limit=20, overlap=0.3)`: ทุกตำแหน่ง `>= thr`, เรียงคะแนนมาก→น้อย, ตัดตัวที่ overlap > 0.3 กับตัวที่เลือกแล้ว (intersection / min(area))
- `wait_for(grab, name, timeout, interval, threshold?, region?)`
- `annotate(screen, matches)`: กรอบเขียว + ป้ายชื่อ/คะแนน (ใช้ในคำสั่ง `find`)
- Parity: ผลลัพธ์ต้องตรงกับ OpenCV ผ่าน `cv2` (พิกัด/คะแนน/ลำดับ) บนภาพเดียวกัน

#### 3.3.1 Optimization (Phase 6 เท่านั้น; ระหว่างพอร์ต `match_threads = 1` = สแกนทีละตัวตามลำดับเดิม)
1. **preload**: โหลด template ที่ใช้บ่อยทั้งหมดตอนเริ่ม (ไม่บล็อก UI)
2. **frame cache**: ต่อ 1 เฟรม จำผล `find(name, thr, region)` และ `exists` — handler หลายตัวถาม template ซ้ำ
3. **batch priority search**: `find_any(frame, names)` และรายการ template ของ handler (`POPUP_TEMPLATES`, `ALWAYS_CLICK_TEMPLATES`, …) สแกนขนานกันบน thread pool (worker = min(8, hw_threads)), คืนตัวแรกตามลำดับชื่อ
4. **frame-change skip**: fingerprint (ภาพย่อ) เดิม + สถานะเดิม → ข้ามงานที่รู้คำตอบแล้ว (เปิดเฉพาะเมื่อพิสูจน์แล้วว่าปลอดภัย)
- กติกา: handler ที่มี side effect (tap/swipe/state) ต้องไม่รันขนานกัน; ขนานเฉพาะการค้นหาในเฟรมเดียวกัน

### 3.4 automation engine (`bot/`)
พอร์ต `bot/automation.py` (2,616 บรรทัด) แบบตรงบรรทัด โดยคงชื่อฟังก์ชันและค่าคงที่เดิม

- `RagnarokBot(device, vision, cfg)` มีสถานะภายในครบทุกตัวของ Python (รายการ guard/timestamps/step counters)
- **ลำดับ handler ใน `task_quest` ต้องตรงเป๊ะ** (ตัวไหน true → `continue` ทันที):
  1. `ensure_game_foreground()` (ไม่ใช่ → จัดการแล้ววนใหม่)
  2. `grab()`, เช็คภาพแนวนอน (ไม่ใช่ → sleep 0.5 วนใหม่), นับ cycle, `max_cycles`
  3. `_check_stuck(screen)` → `_restart_game()`
  4. `in_trial_dungeon` → `_mark_trial_entered()`
  5. `_class2_done_pending && has_quest_tracker` → `_on_class2_done()`
  6. `handle_death_screen`
  7. `handle_interrupt_prompt`
  8. `_switch_phase == "goto_login" && handle_return_to_login`
  9. `handle_class_choice`
  10. `handle_board_confirm`
  11. `handle_quest_guide_hud`
  12. `handle_quest_guide_tracking`
  13. `handle_popups`
  14. `handle_jigsaw`
  15. `handle_resist_soldier`
  16. `handle_inventory_close`
  17. `handle_class_check`
  18. `handle_quiz`
  19. `handle_skill_menu`
  20. `handle_stats_screen`
  21. `handle_effect_select`
  22. `handle_forge`
  23. `handle_wish`
  24. `handle_pet_menu`
  25. `handle_photo_mode`
  26. `handle_board_quest`
  27. `handle_board_assignment_search`
  28. `handle_dungeon_entry`
  29. `handle_brave_trial`
  30. `handle_auto_battle`
  31. `handle_dungeon_test`
  32. `handle_login_flow`
  33. `handle_dialogue_choice`
  34. `handle_dialogue`
  35. `handle_interact`
  36. `handle_vehicle_state`
  37. `handle_generic_back`
  38. `_can_act_on_game()` → `device.tap(quest_click_point ± jitter)`
  39. **burst wait**: ในช่วง `quest_click_interval` ทุก `check_interval` (ขั้นต่ำ 0.05): เช็ค `game_in_foreground()` → `grab()` → landscape → เรียกตามลำดับ:
      `handle_interrupt_prompt`, `handle_death_screen`, `handle_popups(quick=true)`, `handle_quest_guide_hud`, `handle_quest_guide_tracking`, `handle_jigsaw`, `handle_effect_select`, `handle_photo_mode`, `handle_dialogue_choice`, `handle_dialogue`, `handle_interact` → เจอ true ใด ๆ → break กลับลูปหลัก
- helper ที่ต้องมีพฤติกรรมตรง: `tap(match)` (click_offset > center, `sleep_human`), `tap_at`, `click`, `find_any`, `handle_item_quantity`, `sleep_human` (สเกล `sleep_scale`, นอนทีละ ≤0.1 วิ เช็ค stop), `request_stop` (response ≤ ~0.1 วิ), `_load_state/_save_state`, `start_account_switch`, `_mark_class2_done_and_switch`, `_finish_account_switch`, `_do_login_inputs`, `_restart_game`, `_check_stuck`, `_select_target_server` (ใช้ OCR), `_title_server_is_target`, `_ocr_*`
- `task_farm`, `run_loop(task, max_cycles)` (มี reconnect loop + launch MuMu เมื่อ reconnect ไม่ได้, หยุดเมื่อครบ/stop), `start_account_switch(reason="manual")`
- **state.json** เขียนผ่าน `bot_state` ทุกครั้งที่ Python เขียน (คีย์และความหมายเดิม: `current_index`, `current_id`, `done_ids`, `trial_entered_ids`, `class2_pending`, `switch_phase`, `target_index`, `last_screen`)
- ข้อความ log ภาษาไทยเหมือน Python (ใช้เป็นข้อกำหนดของ replay/golden)
- โครงไฟล์แนะนำ: `engine.cpp` (constructor/state/loop), `actions.cpp` (tap/grab/foreground/sleep/click), `handlers\popups.cpp`, `handlers\dialogue.cpp`, `handlers\class_login.cpp`, `handlers\quest_guide.cpp`, `handlers\board_brave.cpp`, `handlers\wish_forge_pet_photo.cpp`, `handlers\resist_inventory.cpp`, `handlers\misc.cpp`, `constants.h`
- **ห้ามเดา**: ค่าคงที่ทุกตัวใน `automation.py` (จุดคลิก, รายชื่อ template, timeout, guard) ย้ายมาทั้งหมดก่อน แล้วค่อยลบ dead code ถ้ามีหลักฐาน

### 3.5 OCR
> ระหว่างพอร์ต (Phase 0–5) ค่าเริ่มต้น `ocr_backend = "powershell"` = เรียก `ocr.ps1` เหมือน Python เป๊ะ; WinRT implement ไว้และเทสต์แยก สลับเป็นค่าเริ่มต้นใน Phase 6

- `OcrEngine` (in-process, C++/WinRT): `TryCreateFromUserProfileLanguages()` → `RecognizeAsync` บน `SoftwareBitmap` (Bgra8) ที่สร้างจาก `cv::Mat`; คืน `vector<OcrLine{text,x,y,w,h}>` (bounding union ของคำในบรรทัด, ปัดเศษเหมือน `ocr.ps1`)
- Thread: เรียกจาก worker thread; จัดการ apartment (MTA) และ init WinRT ครั้งเดียว
- Fallback: `ocr.ps1` ผ่าน `powershell.exe` (คัดลอกมาจากโปรเจกต์เดิม) เมื่อ WinRT สร้าง engine ไม่ได้หรือ error — ฟอร์แมต JSON เดิม
- `normalize_text(text)`: เก็บเฉพาะ `[a-z0-9]` หลัง lowercase
- สคริปต์ `bot\ocr.ps1` ต้องอยู่ใน `dist\bot\ocr.ps1` (fallback)

### 3.6 harvest
- พอร์ต `modes\harvest\{logic,settings,items,paths,ipc,worker,pick}.py`
- ไฟล์/โฟลเดอร์ IPC เดิม: `modes\harvest\config.json`, `status.json`, `stop.flag`, `worker.pid`, `templates\` (nav + items), `icons\`
- `status.json` ฟิลด์: `pid, state, message, cycles, selected_item, instance, error, heartbeat, updated_at`; heartbeat ทุก 1 วิ; state: `starting|connecting|running|stopped|error`
- worker รันเป็นโปรเซสแยก: `hail-hydra.exe harvest-worker [--instance N] [--adb-port P] [--item collect/herb_01] [--max-cycles N] [--continuous] [--config PATH] [--dry-run]`
  - exit code: 0 ปกติ, 1 device/worker error, 2 config/template ไม่ผ่าน, 3 มี worker รันอยู่แล้ว (pid alive)
  - GUI (แท็บ Harvest) สั่ง start/stop ผ่านไฟล์ IPC เดิม
- `HarvestBot` ใช้ `RagnarokBot`-independent logic แต่ใช้ `MumuDevice`/`Vision` ร่วม; พอร์ตตรงบรรทัดรวม `status_cb`

### 3.7 CLI (`hail-hydra.exe`)
คำสั่งและ option ตรงกับ `bot.py` (`prog` เปลี่ยนเป็น `hail-hydra`; ข้อความ help ภาษาไทยเหมือนเดิม):
`info`, `launch [--timeout]`, `shot [--name]`, `tap x y`, `swipe x1 y1 x2 y2 [--ms]`, `key KEY`, `apps`, `start [--package]`, `pick NAME [--source PATH] [--roi x,y,w,h]`, `find TEMPLATE [--source PATH] [--region x1,y1,x2,y2] [--threshold T] [--all] [--max N] [--out PATH]`, `accounts [--file]`, `state`, `reset-state`, `switch [--index N] [--cycles N]`, `clean [--max N] [--days D]`, `run --task quest|farm [--cycles N]`, `harvest-worker ...`
common options: `--instance`, `--port`, `--wait` (default 15)
- `pick` ที่ไม่มี `--roi`: Python ใช้ `cv2.selectROI` (highgui) — ใน C++ ให้ implement หน้าต่างเลือก ROI แบบง่าย (Win32+GDI หรือ ImGui overlay) ใน exe เดียวกัน; ถ้าไม่มีหน้าจอ interactive (ไม่ใช่ console ปกติ) → error บอกให้ใช้ `--roi`
- `find` เขียนภาพ annotate `screenshots\debug_<name>.png` และ prune ตาม config
- exit code ตรงตาม Python (0 สำเร็จ, 1 ไม่พบ/ล้มเหลว, 2 config ผิด)

### 3.8 GUI (`hail-hydra-gui.exe`, Dear ImGui + Win32 + D3D11)
- ฟอนต์: โหลด `C:\Windows\Fonts\Leelawadee UI` (ไฟล์ `LeelawAT.ttf`/`leelawui.ttf`; fallback `tahoma.ttf`) ขนาด 18 + glyph range ไทย+ละติน; ถ้าไม่พบฟอนต์ → แจ้งเตือนและ fallback ฟอนต์ ImGui (อังกฤษ)
- Layout หลัก: แถบแท็บด้านบน + สถานะล่าง; ดีไซน์มืดคล้ายของเดิม
- แท็บ:
  1. **หลัก**: เลือก task (quest/farm), max cycles, บัญชีที่จะสลับ (combo จาก accounts + สถานะ done), ปุ่ม เริ่ม/หยุด/สลับบัญชี, สถานะ (elapsed, รอบ, บัญชีปัจจุบัน, state), log view (เลื่อนตามอัตโนมัติ, สีตามระดับ), preview ภาพหน้าจอล่าสุด
  2. **บัญชี**: ตาราง accounts (ลำดับ, id, pass แบบ mask, note, done mark จาก state), เพิ่ม/แก้/ลบ/เลื่อนขึ้นลง/บันทึก/โหลดใหม่/เปิด Notepad; มี modal dialog ของ ImGui; เตือนก่อนออกถ้ายังไม่บันทึก; ล็อกการแก้ระหว่างบอทรัน
  3. **ตั้งค่า**: ฟิลด์ทุกตัวของ config (มีชนิด/validation เหมือน `values_from_config`/`settings_from_values`), บันทึก (atomic) / รีเซ็ตค่าเริ่มต้น
  4. **เครื่องมือ**: ข้อมูล MuMu/ADB, เปิด MuMu, เริ่มเกม, แคปภาพ, เปิดโฟลเดอร์ screenshots, ลบภาพเก่า, รีเซ็ต state, สลับบัญชี (ทำงานใน worker thread + แสดงผลลัพธ์)
  5. **Harvest**: ฟิลด์ของ `modes\harvest\config.json` (instance, item, continuous, max_cycles, timings), เลือกไอเทม (ไอคอนจาก `modes\harvest\icons` + templates), เริ่ม/หยุด worker (spawn `hail-hydra.exe harvest-worker`), แสดง status จาก `status.json` (poll), log
- Threading: บอท/เครื่องมือรันบน `std::jthread`; UI thread ห้ามบล็อก; สื่อสารผ่านคิว thread-safe (log + สถานะ + path ภาพ preview); ปุ่มหยุดเรียก `request_stop`
- D3D11: อัปโหลดภาพ preview เป็น texture (รีไซซ์พอดีหน้าต่าง, รองรับภาพ BGRA)
- ปิดหน้าต่าง: ถ้าบอทกำลังรัน → ยืนยัน/หยุดให้เรียบร้อยก่อนออก (เหมือน `on_close`/`_shutdown`)
- ค่าเริ่มต้นหน้าต่าง 1200×800, title "Hail Hydra", ไอคอนจาก `assets\icon_hz.ico` (ฝัง resource หรือโหลดไฟล์)
- การเปิดจาก `Run-Hail-Hydra.bat`: เปิด `hail-hydra-gui.exe` (เหมือนเดิม)

---

## 4. ความเข้ากันได้ของข้อมูลและ assets

- แหล่งคัดลอก (อ่านจาก `D:\project\hail-hydra`): `templates\**`, `assets\**`, `modes\harvest\config.json`, `modes\harvest\templates\**`, `bot\ocr.ps1`, `accounts.example.txt`, `accounts.example.json`
- **ไม่คัดลอกอัตโนมัติ**: `accounts.txt`, `accounts.json`, `state.json`, `config.json` จริง, `logs\`, `screenshots\`, `modes\harvest\status.json`, `worker.pid`, `stop.flag`
- `dist\config.json` สร้างจากค่าเริ่มต้นของ struct (หรือสำเนา config ตัวอย่างที่ไม่มีข้อมูลส่วนตัว) — ต้องมีคีย์ครบเหมือนของเดิม
- `.gitignore`: `dist/`, `build/`, `out/`, `vcpkg_installed/`, `logs/`, `screenshots/`, `accounts.txt`, `accounts.json`, `state.json`, `*.user`, `modes/harvest/status.json`, `*.pid`, `*.flag`
- ไฟล์ที่ผู้ใช้มีอยู่เดิม (config/accounts/state) ใช้ต่อได้ทันทีเมื่อวางคู่ exe
- ทุกการเขียนไฟล์ที่ผู้ใช้อาจแก้พร้อมกัน (config, accounts, state, status) ต้อง atomic + retry เหมือน Python

---

## 5. คีย์ config ที่เพิ่ม (ไม่บังคับ — ไม่มีก็ใช้ค่าเริ่มต้น)
| คีย์ | ค่าเริ่มต้นช่วงพอร์ต (Phase 0–5) | ค่าเริ่มต้นเป้าหมายหลังจูน (Phase 6+) | ความหมาย |
|---|---|---|---|
| `adb_transport` | `"process"` | `"auto"` (socket → fallback process) | `"auto"` / `"socket"` / `"process"` |
| `foreground_cache_ms` | `0` | `0` (จะเปิดเฉพาะถ้าพิสูจน์แล้วว่าปลอดภัย) | cache ผล foreground check (0 = ปิด) |
| `match_threads` | `1` | `0` (auto) | จำนวน worker สำหรับ batch matching (0 = auto, 1 = ปิดขนาน) |
| `ocr_backend` | `"powershell"` | `"auto"` (WinRT → PS fallback) | `"auto"` / `"winrt"` / `"powershell"` |

- ค่าเริ่มต้นช่วงพอร์ตต้องทำให้พฤติกรรมตรงกับ Python (ดู §1.4); การเปลี่ยนค่าเริ่มต้นเป็นงานของ Phase 6 เท่านั้น
- การบันทึกจาก GUI ต้องคงคีย์เหล่านี้และคีย์ที่ไม่รู้จักในไฟล์เดิม (เหมือน `Config.save`)

---

## 6. Build / Toolchain / Packaging

### 6.1 `scripts\bootstrap.ps1`
- ตรวจ/ติดตั้ง: VS Build Tools 2022 workload `Microsoft.VisualStudio.Workload.VCTools` (+ Windows 11 SDK, CMake tools), Git for Windows, vcpkg (clone `C:\vcpkg` + bootstrap), เปิดใช้ vcpkg integration ผ่าน CMake toolchain file
- ต้องรันได้ซ้ำได้ (idempotent) และ log ชัดเจน; ต้องมีอินเทอร์เน็ต

### 6.2 CMake
- `vcpkg.json` dependencies: `opencv4[core,imgproc,imgcodecs]`, `nlohmann-json`, `imgui[d3d11-binding,win32-binding]`, `cppwinrt`, `doctest`, `spdlog` (เลือกใช้หรือไม่ใช้ก็ได้)
- `CMakePresets.json`: `windows-x64-debug`, `windows-x64-release` (Ninja หรือ VS generator, `VCPKG_TARGET_TRIPLET=x64-windows-static`, `CMAKE_TOOLCHAIN_FILE`)
- OpenCV modules ที่ปิดได้ปิดเพื่อลดขนาด; ไม่ link `opencv_highgui`, `opencv_videoio`, `opencv_dnn`
- `dist\`: `hail-hydra.exe`, `hail-hydra-gui.exe`, `Run-Hail-Hydra.bat`, `bot\ocr.ps1`, `templates\`, `assets\`, `modes\harvest\...`, config/example/README

### 6.3 `scripts\package.ps1`
build Release → ประกอบ `dist\` → `Compress-Archive` เป็น `dist\hail-hydra-cpp-windows-x64.zip`

---

## 7. ประสิทธิภาพ: การวัดและเป้าหมาย

### 7.1 วิธีวัด
- **Baseline (exe เดิม)**: จับเวลา wall-clock หลายรอบ: `hail-hydra.exe shot`, `hail-hydra.exe find <tpl>` (หรือคำสั่งที่มีใน exe เดิม), `hail-hydra.exe run --task quest --cycles 3` (ถ้าอนุญาตให้รันกับ MuMu จริง) + อ่าน timestamp ใน `logs\`
- **C++ microbench** (`hail-hydra.exe bench …` หรือ test): 
  - `tap` ผ่าน socket vs spawn `adb.exe` (ต่อคำสั่ง, N=100)
  - `screencap` raw ผ่าน socket vs spawn (`adb exec-out`) — เวลาและ MB/s
  - `cv::matchTemplate` ต่อ template (rgb / gray / white_text / masked, เต็มจอ 1600×900) เดี่ยว vs batch ขนาน
  - `foreground_package()` ผ่าน socket vs process
  - WinRT OCR vs PowerShell OCR (ภาพหน้าเลือกเซิร์ฟเวอร์)
- **ตัวชี้วัดหลัก**: เวลาต่อ 1 cycle ของ `task_quest` บนหน้าเกมปกติ (grab + foreground + handler chain ที่ไม่เจออะไร + tap + burst), p50/p95 ของเวลาแตะ→คลิก, เวลา `shot`, เวลา OCR

### 7.2 เป้าหมายเบื้องต้น (ปรับหลัง baseline)
| รายการ | เป้า |
|---|---|
| ADB command ผ่าน socket | ≤ 25% ของเวลาสร้าง `adb.exe` ต่อคำสั่ง |
| `screenshot()` | เร็วขึ้น ≥ 30% และไม่มีการ copy เกินจำเป็น |
| `shot` (end-to-end) | เร็วขึ้น ≥ 40% |
| loop idle (ไม่มี handler ไหน true) | เร็วขึ้น ≥ 2× |
| OCR หน้าเลือกเซิร์ฟเวอร์ | ≤ 300 ms (จากเดิม ~0.5–1 วิ) |
| เวลาเปิด GUI → พร้อมใช้ | ≤ 2 วิ |
| ขนาด release | ไม่เกิน ~80 MB (ไม่รวม assets) — เป้าหมายชั่วคราว ปรับหลังวัดจริง |

---

## 8. การทดสอบ

1. **Unit (doctest, CTest)**
   - พอร์ตเทสต์เดิม 10 ไฟล์: `test_death_savepoint`, `test_gui_flow` (ตรรกะ form/config, ไม่ผูก Tk), `test_harvest_ipc`, `test_harvest_mode`, `test_interrupt_prompt`, `test_persistence`, `test_popup_repeat`, `test_resist_soldier`, `test_stop`, `test_unicode_path`
   - ใช้ `IDevice`/`IVision` (abstract) + fake เหมือน Python; automate engine ต้องเทสต์ได้โดยไม่ต้องมี MuMu
   - เทสต์ core: config load/save/atomic/คีย์แปลกปลอม, accounts txt/json round-trip + error, state, paths, utf8 BOM, unicode path
   - เทสต์ vision: golden — ใช้ภาพจริงใน `screenshots\` + template จาก `templates\` เก็บ expected (ชื่อ, score ±1e-4, x,y) ไว้ใน `tests\golden\*.json`; ครอบคลุม rgb, gray, white_text, mask alpha, region, click_offset, threshold sidecar, find_all/overlap
   - เทสต์ adb protocol: fake TCP server ในเครื่อง (listen 127.0.0.1:random port) จำลอง `OKAY/FAIL`, payload, hex length, การแบ่ง packet, timeout, transient error → retry
2. **Replay**: บันทึก session (รายการ `{t_ms, screen_png/หรือ hash, event}` + expected decision จาก log/observed ของ old exe) → ป้อนเข้า engine ผ่าน fake device/vision → assert ลำดับการตัดสินใจเหมือนเดิม; อย่างน้อย: หน้า title/login, หน้าเควสปกติ, death screen, interrupt prompt, popup, resist soldier, class check
3. **Integration (ต้องมี MuMu + เกม)**: `info`, `shot`, `tap`, `start`, `run --task quest --cycles 2-3`, harvest `--dry-run` + 1 รอบ; เปรียบเทียบ log กับ old exe ในสถานะเดียวกัน
4. **GUI smoke (manual)**: เปิด/ปิดทุกแท็บ, แก้/บันทึก accounts/config, เริ่ม/หยุดบอท, preview ภาพ, ฟอนต์ไทยแสดงครบ, start/stop harvest worker
5. **CI local script**: `scripts\build.ps1 -Test` รัน configure+build+tests

---

## 9. เฟสและเกณฑ์ผ่าน

| เฟส | งาน | ผ่านเมื่อ |
|---|---|---|
| **0** | `bootstrap.ps1` ติดตั้ง toolchain; init git repo; CMake เปล่า + vcpkg manifest; `sync-assets.ps1`; วัด baseline exe เดิม + microbench transport/vision/OCR | build target เปล่าได้, tests รันได้, มีตัวเลข baseline + microbench |
| **1** | core + device (MumuDevice + adb process transport เป็นค่าเริ่มต้น; AdbClient socket เขียนไว้แต่ปิด) + vision (parity, ไม่มี batch/cache) + unit/golden tests | golden ผ่าน, fake adb server ผ่าน, `info/shot/tap` ใช้กับ MuMu จริงได้ และ log ตรงกับ old exe |
| **2** | CLI ครบทุกคำสั่ง + prune + pick (ROI picker) + find annotate | ทุกคำสั่งทำงานเทียบเท่า old exe |
| **3** | automation engine: constants + actions + handlers ทั้งหมด + task_quest/farm/run_loop + state/accounts switch + OCR (WinRT implement ไว้, ค่าเริ่มต้นยังเป็น `ocr.ps1`) | เทสต์พอร์ตทั้งหมดผ่าน, replay ผ่าน, รันจริง `quest --cycles 3` ได้, ลำดับ handler/log ตรง old exe |
| **4** | harvest worker + logic + ipc | unit tests เดิมผ่าน, worker dry-run/1 รอบผ่าน, status/IPC เข้ากันได้ |
| **5** | GUI ImGui ครบ 5 แท็บ + preview + Worker threads (ยังไม่ optimize) | GUI smoke ผ่าน, ใช้งานจริงแทน old GUI ได้ |
| **6** | **จูนความเร็วเท่านั้น**: สลับ default `adb_transport=auto`, เปิด batch matching/preload/frame cache, `ocr_backend=auto`, foreground cache (ถ้าผลดี), pipeline — ทีละอย่าง พร้อม benchmark + parity ซ้ำ | ถึงเป้าประสิทธิภาพใน §7.2 และ parity/replay ยังผ่านทุกรายการ |
| **7** | package.ps1 + zip + README + `.gitignore` ตรวจ secrets | zip แตกแล้วรันได้บนเครื่องที่ไม่มี Python/VS |

แต่ละเฟสจบด้วย build เขียว + tests ผ่าน + commit ใน git repo ใหม่; Phase 0–5 ห้ามมี optimization ที่เปลี่ยนพฤติกรรม (ดู §1.4)

---

## 10. ความเสี่ยงและการลดความเสี่ยง
| ความเสี่ยง | ระดับ | การลด |
|---|---|---|
| `automation.py` 2,616 บรรทัด รายละเอียดเยอะ (guard, magic number, ลำดับ) พอร์ตคลาดเคลื่อน | สูง | พอร์ตตรงบรรทัด, คงชื่อ/ข้อความ log, unit tests + replay, แบ่ง commit ตามกลุ่ม handler, ห้าม optimize ก่อน parity ผ่าน |
| ADB socket protocol ต่างตามเวอร์ชัน MuMu/adb | กลาง | คง fallback `adb.exe` + คีย์ `adb_transport`; ทดสอบกับ MuMu จริงตั้งแต่ Phase 1 |
| OpenCV เวอร์ชันใหม่ให้คะแนนต่างเล็กน้อย | ต่ำ | golden มี tolerance; ตรึงเวอร์ชันใน vcpkg baseline |
| ฟอนต์/การพิมพ์ไทยใน ImGui | กลาง | ใช้ Leelawadee UI/Tahoma + glyph range ไทย; ช่องกรอกที่ต้องการไทยใช้ Notepad fallback ได้ |
| WinRT OCR ใช้ไม่ได้ในบางเครื่อง (ภาษาไม่ติดตั้ง) | ต่ำ | fallback `ocr.ps1`; `ocr_backend` config |
| ไม่มี Python สำหรับเทียบผลตรง ๆ | กลาง | ใช้ exe เดิมเป็น reference, golden จากสูตร OpenCV, replay log, เทียบ two-exe smoke test |
| ติดตั้ง toolchain ใช้เวลา/เน็ต | ต่ำ | `bootstrap.ps1` idempotent + log; ทำ Phase 0 ก่อนเป็นลำดับแรก |
| ขนาด exe/เวลา build (OpenCV static) | ต่ำ | link เฉพาะ module, ปิด module ที่ไม่ใช้, preset Debug/Release แยก |

---

## 11. สิ่งที่ต้องทำตอนสลับเข้าโหมด build (Phase 0 ลำดับแรก)
1. สร้างโครง repo ใน `D:\project\hail-hydra-cpp` + `git init` + `.gitignore` + `SPEC.md` (ไฟล์นี้)
2. เขียน `scripts\bootstrap.ps1` และรัน (ต้องใช้อินเทอร์เน็ต; ใช้เวลา 15–40 นาที)
3. เขียน `vcpkg.json`, `CMakeLists.txt`, `CMakePresets.json`, target เปล่า, `tests\smoke_test.cpp`
4. เขียน `scripts\sync-assets.ps1` คัดลอก assets/templates ตัวอย่างเข้า `dist\`
5. วัด baseline ด้วย exe เดิม + เขียน microbench เบื้องต้น; บันทึกตัวเลขลง `docs\baseline.md`
