# Phase 6 — Performance tuning (measurements, parity, targets)

วันที่วัด: 2026-12-29 · commit ฐาน: `93b3c6d` (Phase 7 prep)
เครื่อง: AMD Ryzen 5 2600X (6C/12T), 32 GB RAM, Windows 11 IoT Enterprise LTSC x64,
MSVC 14.44 / OpenCV 4.14.0 (vcpkg `x64-windows-static`)

> **หมายเหตุสำคัญ:** ตอนวัด Phase 6 ไม่มี MuMu instance/อุปกรณ์ ADB ต่ออยู่
> (`adb devices` ว่าง; `MuMuManager info` = `is_process_started: false`) และไม่ได้สั่งเปิด
> emulator/เกมเพื่อหลีกเลี่ยงรบกวนผู้ใช้ จึงไม่สามารถวัด `shell`/`foreground`/`screencap`
> กับอุปกรณ์จริงได้ในรอบนี้ — ตัวเลข transport ฝั่งอุปกรณ์อ้างอิง `docs/baseline.md`
> (วัดตอนที่ MuMu รันอยู่) และมี proxy `host:devices` ที่วัดได้โดยไม่ต้องมีอุปกรณ์
> ส่วน vision/OCR วัดบน fixture จริงได้ครบ

## 1. สิ่งที่เปลี่ยนใน Phase 6

| คีย์ config | ก่อน (Phase 0–5) | หลัง (Phase 6 default) | legacy ยังใช้ได้ |
|---|---|---|---|
| `adb_transport` | `"process"` | `"auto"` (socket → fallback `adb.exe`) | `"process"`, `"socket"` |
| `match_threads` | `1` | `0` (auto = min(8, hw_threads); เครื่องนี้ = 8 workers) | `1` = serial/no cache/no preload, `>1` = จำนวน worker |
| `ocr_backend` | `"powershell"` | `"auto"` (WinRT → PowerShell fallback) | `"powershell"`, `"winrt"` |
| `foreground_cache_ms` | `0` | `0` (ยังปิด) | เปิดได้ด้วยค่า ms > 0 |

รายละเอียดที่ทำ:

1. **Config defaults** (`src/core/config.h`): เปลี่ยนเป็น target defaults ตาม SPEC §5;
   `scripts/sync-assets.ps1` สร้าง `dist\config.json` พร้อม 4 คีย์นี้; GUI settings form
   และ `Config::load/save` ยังคงคีย์เดิม/คีย์ที่ไม่รู้จักไว้เหมือนเดิม
2. **ADB auto transport** (`src/device/mumu_device.cpp`):
   - `shell` / `exec:screencap` (raw) ผ่าน `AdbClient` socket
   - `connect()`/`reconnect()` ใช้ `host:connect` + `host:devices` ผ่าน socket เมื่อทำได้
     (fallback `adb.exe connect`/`adb devices` ในโหมด `auto`)
   - `auto`: ถ้า socket ล้มเหลวต่อคำสั่งจะ fallback ไป `adb.exe`; ถ้าเชื่อม ADB server
     ไม่ได้จะลอง `adb.exe start-server` ครั้งเดียวแล้ว fallback; `reconnect()` reset
     สถานะ socket เพื่อลองใหม่
   - `socket`: ไม่ fallback สำหรับคำสั่งที่รองรับ (โยน error ตามเดิม)
   - `process`: ใช้ `adb.exe` เหมือน Python ทุกคำสั่ง
3. **Vision** (`src/vision/vision.*`, `src/bot/interfaces.h`, `src/bot/actions.cpp`,
   handlers):
   - **Frame cache**: ต่อ 1 เฟรม เก็บผล `find(name, effective_threshold, resolved_region)`
     และ `exists(name)`; key = ชื่อ + ค่า threshold จริง (bits) + region จริง;
     invalidate เมื่อ `Vision::set_frame(screen)` (engine เรียกใน `grab()` ก่อน handler
     ทุกครั้ง) หรือเมื่อ `find` เจอ `cv::Mat` คนละ buffer/ขนาด/type/step
     (เก็บ `cv::Mat` header ของเฟรมไว้กัน allocator reuse ที่อยู่เดิม) หรือ `clear_cache()`
   - **Batch priority search**: `Vision::find_any(screen, names, threshold, region)`
     ทำงานบน thread pool (worker = `min(8, hw_threads)` เมื่อ `match_threads=0`)
     แต่คืนตัวแรกตามลำดับ `names` เสมอ; `match_threads=1` = loop serial เดิม
   - **Preload**: `Vision::preload`/`preload_async` โหลด template ล่วงหน้าแบบ background
     (thread-safe load cache) เมื่อ engine เริ่มและ `match_threads != 1`; ไม่บล็อก UI
   - Handler ที่วน template list (`handle_popups`, `handle_class_choice`, `handle_quiz`,
     `handle_dialogue_choice`, `handle_interact`, `in_trial_dungeon`, `handle_inventory_close`,
     `handle_auto_battle` proceed loop, `handle_effect_select`) เปลี่ยนมาเรียก `find_any`
     โดยคงลำดับ/เงื่อนไข/log/side effect เดิม; handler ที่มี side effect ยังรัน serial
   - `IBotVision::find_any`/`begin_frame` มี default เป็น loop เดิม/no-op เพื่อให้ fake
     vision ในเทสต์และ legacy path ไม่เปลี่ยนพฤติกรรม
4. **Foreground cache** (`src/bot/actions.cpp`, `src/bot/engine.h`, handlers):
   - cache ผล `foreground_package()` ตาม TTL `foreground_cache_ms` (default 0 = ปิด)
   - invalidate ทันทีที่ `start_app()` (ทั้งใน `_handle_not_game_foreground` และ
     `_restart_game`), หลัง `force-stop`, `start_account_switch`, `_finish_account_switch`,
     `_do_login_inputs` (phase เปลี่ยน), `handle_return_to_login`, และหลัง `reconnect`/
     `launch` ใน `run_loop`
5. **OCR**: default `auto`; WinRT in-process ก่อน fallback `bot\ocr.ps1` เมื่อสร้าง engine
   ไม่ได้/error; `powershell` ยังเลือกใช้ได้
6. **Microbenchmark**: `hail-hydra.exe bench [--runs N] [--json] [--source PATH] [--serial SERIAL]`
   (`src/cli/bench.cpp`) — dev-only ไม่แตะคำสั่ง CLI เดิม; transport ใช้ `shell echo hi`
   เป็น proxy (ไม่ส่ง tap/swipe/key/start ไปยังเกม)

## 2. Commands ที่ใช้

```powershell
# build + tests (131 test cases)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Test

# Phase 6 microbenchmarks (table / JSON)
.\dist\hail-hydra.exe bench --runs 20
.\dist\hail-hydra.exe bench --runs 20 --json > docs\phase6-bench.json

# golden/parity: test_phase6.cpp เปรียบเทียบ legacy (match_threads=1) vs optimized (0)
# บน tests\golden\vision_golden.json exact score/x/y/w/h/order + find_any order
.\build\windows-x64-release\bin\hail_hydra_tests.exe --test-case="*Phase 6*"

# CLI parity smoke (legacy vs optimized config, --source ไม่ต้องมีอุปกรณ์)
#   config: match_threads=1/powershell/process  vs  match_threads=0/auto/auto
.\dist\hail-hydra.exe find popup_close --source tests\fixtures\screenshots\evcap_5_08.png --out <tmp>
# -> ทั้งสอง config: พบ 'popup_close' คะแนน 0.989 ที่ x=1160 y=190 48x48 เหมือนกัน

# startup / CLI timing (median 10 รอบ)
.\dist\hail-hydra.exe state                 # ~12.1 ms (legacy exe เดิม ~351 ms)
.\dist\hail-hydra.exe find menu_open_btn --source tests\fixtures\screenshots\evcap_5_08.png --out <tmp>
                                             # ~76.1 ms (legacy exe เดิม ~349 ms)
```

## 3. ผลวัดจริง (Phase 6)

### 3.1 Vision — single template (legacy serial, ไม่มี cache, 1600x900, fixture `evcap_5_08.png`)

| template | mode / region | C++ median | C++ p95 | Python baseline (`docs/baseline.md`) |
|---|---|---:|---:|---:|
| `interact_pill` | rgb + region | 34.22 ms | 37.30 ms | 45.13 ms |
| `menu_open_btn` | rgb + region | 1.14 ms | 1.20 ms | 2.20 ms |
| `popup_close` | gray full-screen | 62.17 ms | 73.30 ms | 77.98 ms |
| `auto_label_on` | white_text + region | 0.28 ms | 0.29 ms | 2.20 ms (คนละ template/screen) |
| `generic_back_arrow` | white_text + region | 1.20 ms | 1.27 ms | — |
| `quest_hud_guide_label` | masked full-screen (alpha mask) | 225.97 ms | 241.13 ms | — |
| `attack_btn` | rgb + region | 1.86 ms | 1.98 ms | 2.54 ms |

> ตัวเลข Python baseline วัดบนภาพ/ชุด template คนละ fixture (`screenshots\20261229_012123.png`,
> template จาก `D:\project\hail-hydra\templates` 302 ไฟล์) จึงเทียบแบบ indicative เท่านั้น;
> สำหรับ fixture เดียวกัน C++ legacy (OpenCV 4.14) ให้ผลตรง golden ภายใน tolerance 2e-4

### 3.2 Vision — batch priority search (`find_any`, 7 template)

| งาน | serial (`match_threads=1`) | parallel (`match_threads=0`, 8 workers) | speedup | ผลตรงกัน |
|---|---:|---:|---:|---|
| `evcap_5_08.png` (เจอ `menu_open_btn` ที่ลำดับ 2) | 35.70 ms (p95 37.99) | 63.85 ms (p95 67.67) | **0.56×** (parallel ช้ากว่า) | ✅ |
| `login_state.png` (ไม่มี match → สแกนครบทั้ง 7) | 67.27 ms (p95 68.61) | 30.81 ms (p95 35.01) | **2.18×** | ✅ |
| frame cache repeat hit (7 template, เฟรมเดิม) | — | **0.017 ms** (p95 0.030) | ~2,000–4,000× vs single match | ✅ |

ข้อสังเกตที่รายงานตรง ๆ: `find_any` แบบขนานคำนวณทุกชื่อในรายการพร้อมกัน (ไม่ยกเลิก
งานที่เหลือเมื่อเจอตัวแรก) เพื่อให้ผล deterministic ตามลำดับชื่อ — ถ้ารายการมีตัวที่ match
เร็วมากอยู่ต้นรายการและมี template แพง ๆ อยู่ท้ายรายการ (เช่น gray/masked เต็มจอ) จะช้ากว่า
serial; แต่กรณี idle/ไม่มี match (พบบ่อยในลูปหลัก) ได้ ~2.2× และ frame cache ทำให้ query ซ้ำ
ในเฟรมเดียวกันแทบไม่มีต้นทุน

### 3.3 OCR — `tests\fixtures\screenshots\login_state.png` (5 บรรทัด)

| backend | n | median | p95 | ผลลัพธ์ |
|---|---:|---:|---:|---|
| WinRT (in-process, default `auto`) | 20 | **25.40 ms** | 29.31 ms | 5 บรรทัด |
| PowerShell (`bot\ocr.ps1`, legacy) | 2 | 1681.01 ms | 1983.83 ms | 5 บรรทัด |
| legacy baseline (`docs/baseline.md`) | 4 | 2561.7 ms | — | 5 บรรทัด |

- speedup ≈ **66×** (WinRT vs PowerShell C++); เทียบ legacy baseline ~2.56 s → ~25 ms ≈ **100×**
- `results_equal = true` (ข้อความ + x/y/w/h ทุกบรรทัดตรงกัน) — ผ่าน `test_ocr.cpp` ด้วย

### 3.4 ADB transport

รอบนี้ไม่มีอุปกรณ์ต่ออยู่ จึงวัดเฉพาะ `host:devices` proxy (เปิด connection ใหม่ต่อคำสั่ง
เหมือน baseline):

| คำสั่ง | วิธี | n | median | p95 | หมายเหตุ |
|---|---|---:|---:|---:|---|
| `host:devices` (proxy) | socket (`AdbClient`) | 20 | 0.351 ms | 15.223 ms | p95 สูงเพราะ jitter ของ Windows/adb server เป็นครั้งคราว |
| `adb devices` (proxy) | spawn `adb.exe` | 20 | 33.649 ms | 34.975 ms | ~1–5% ของเวลา spawn (median) |

ตัวเลขอ้างอิงอุปกรณ์จริง (baseline Phase 0, MuMu รันอยู่):

| คำสั่ง | spawn `adb.exe` median | raw socket median | socket / spawn |
|---|---:|---:|---:|
| `shell echo hi` | 67.4 ms | 13.3 ms | **19.7%** |
| foreground (`dumpsys window`) | 100.7 ms | 51.0 ms | 50.6% |
| `exec-out screencap` raw 1600x900 | 417.8 ms | 369.8 ms | 88.5% (−11.5%) |

Phase 6 code ใช้ socket path เดียวกัน (`AdbClient`) กับ `shell`/`exec:screencap`/
`connect`/`host:devices`; unit test ใหม่ (`test_adb_client.cpp`) ตรวจ:
- `MumuDevice` โหมด `socket` และ `auto` เรียก `shell`, `foreground_package`, `screenshot`
  (raw header fmt=5 BGRA→BGR) ผ่าน fake ADB TCP server ได้ผลถูกต้อง
- `connect`/`reconnect`/`adb_devices` ผ่าน `host:connect`/`host:devices` socket
- `auto` fallback ไป `adb.exe` เมื่อ socket ต่อไม่ได้ (ใช้ `tests\fake_adb.exe`)
- `socket` ไม่ silent fallback เมื่อ server ตอบ FAIL
- โหมด `process` (legacy) ยังทำงานเหมือนเดิมผ่าน `fake_adb.exe`

## 4. เทียบเป้าหมาย SPEC §7.2

| รายการ | เป้า | ผล Phase 6 | สถานะ |
|---|---|---|---|
| ADB command ผ่าน socket | ≤ 25% ของเวลา spawn | baseline อุปกรณ์จริง `shell echo hi` = 19.7% (13.3/67.4 ms); รอบนี้วัด live ไม่ได้ (ไม่มีอุปกรณ์) — proxy `host:devices` median ~1%, p95 jitter สูง | ✅ ตามหลักฐาน baseline (live re-check รออุปกรณ์ต่อ) |
| `screenshot()` | เร็วขึ้น ≥ 30% และไม่ copy เกินจำเป็น | baseline อุปกรณ์จริง raw socket 369.8 vs 417.8 ms = −11.5% (device-bound ~350 ms); ยังมี `cvtColor` หนึ่งครั้ง BGRA→BGR ตาม API; ไม่มี live measurement รอบนี้ | ❌ ไม่ถึง 30% ฝั่ง transport เพียงอย่างเดียว (ข้อจำกัด adbd/อุปกรณ์) |
| `shot` end-to-end | เร็วขึ้น ≥ 40% | ไม่ได้วัด live (ไม่มีอุปกรณ์); ฝั่ง startup C++ วัดได้ ~12 ms vs legacy ~351 ms และ `find --source` 76 ms vs legacy 349 ms (−78%) → คาดว่า startup saving ช่วย `shot` ได้มาก แต่ไม่ยืนยัน Without device | ⚠️ ยังไม่ยืนยัน (device-bound) |
| loop idle (ไม่มี handler true) | เร็วขึ้น ≥ 2× | batch full scan 2.18× (vision matching); foreground cache default 0; frame cache ลด query ซ้ำเหลือ ~0.017 ms; ยังไม่ได้วัด 1 cycle จริงกับเกม | ⚠️ บางส่วนผ่าน (vision) — full-cycle live ยังไม่วัด |
| OCR หน้าเลือกเซิร์ฟเวอร์ | ≤ 300 ms (จาก ~0.5–1 วิ / legacy 2.56 วิ) | **25.4 ms** median (WinRT, default auto), p95 29.3 ms | ✅ ผ่าน (เกินเป้า) |
| เปิด GUI → พร้อมใช้ | ≤ 2 วิ | ไม่ได้วัดใน Phase 6 (ไม่เปลี่ยนโครงสร้าง GUI; preload เป็น background เมื่อเริ่มบอท) | ⚠️ ยังไม่วัด |
| ขนาด release | ≤ ~80 MB (ไม่รวม assets) | `hail-hydra.exe` 4.5 MB + `hail-hydra-gui.exe` 5.1 MB (static CRT/OpenCV) | ✅ ผ่าน |

## 5. Verification / parity

- `powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Test`
  → **100% tests passed**; doctest **131 test cases / 2558 assertions ผ่านทั้งหมด**
  (เดิม 123 + ใหม่ 8: frame cache, find_any determinism, preload thread-safety,
  golden legacy-vs-optimized parity, foreground cache, 3 ADB socket/auto/process tests)
- Golden vision: `Vision` optimized default (`match_threads=0`) ให้ผลตรง golden เดิมทุกเคส;
  `tests\test_phase6.cpp` ตรวจ legacy (`match_threads=1`, ไม่มี cache) vs optimized (`0`)
  ให้ผล `find`, `find_all`, `find_any` เหมือนกันทุก field (score/x/y/w/h/ลำดับ) บน fixture จริง
- CLI `find --source` ด้วย config legacy (`process`/`match_threads=1`/`powershell`) และ
  optimized (`auto`/`0`/`auto`) ให้ผลเหมือนกันทุกตัวอักษร (ทดสอบ `popup_close` และ
  `menu_open_btn`; `adb_transport` ไม่มีผลเพราะใช้ `--source`)
- `docs\phase6-bench.json` เก็บผล bench แบบ machine-readable (runs=20)

## 6. ความเสี่ยง/ข้อควรระวัง

- `match_threads=1` คืนพฤติกรรม legacy เป๊ะ (serial, ไม่มี frame cache/preload)
- frame cache สมมติว่า `cv::Mat` ของเฟรมไม่ถูกแก้ไขในที่เดิมระหว่างเฟรม; engine เรียก
  `begin_frame` (`Vision::set_frame`) ทุกครั้งที่ `grab()` และ `find()` ตรวจ identity
  ของ buffer อัตโนมัติ; ถ้าโค้ดภายนอกแก้ pixel ในMat เดิมโดยไม่เรียก `set_frame`
  ต้องเรียก `set_frame(screen)` เอง
- `find_any` ขนานแบบไม่ยกเลิกงานท้ายรายการ (ผล deterministic) — รายการที่มี template
  แพง ๆ ต่อท้ายและ match เร็วอยู่ต้นรายการอาจช้ากว่า serial (ดู §3.2)
- `auto` transport: ถ้า socket ล้มเหลวชั่วคราวจะ fallback ไป `adb.exe` ต่อคำสั่ง;
  ถ้า ADB server ไม่ทำงานจะลอง `start-server` ครั้งเดียว; ทุก error ยังผ่าน retry 3 ครั้ง
  + reconnect แบบเดิม
- `foreground_cache_ms` default 0 (ไม่เปิด) — ถ้าผู้ใช้เปิดเองต้องยอมรับว่า foreground
  อาจค้างได้นานสุด TTL; มี invalidation ตามจุดเปลี่ยน state/start_app แล้ว
