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

## Post-release bug fixes (intentionally deviating from Python)

รายการที่แก้หลัง release เพราะเป็นบั๊กจริงในเกม (ไม่ใช่ quirk ที่ต้องคงไว้):

- **2026-12-30 — บอทค้างหน้า Life Jobs ไม่กด `เริ่มรวบรวม` ซ้ำเมื่อ tap แรกถูกกลืน**
  - อาการ: worker log มี `tap nav/start_collect ...` และ `กดเริ่มเก็บเกี่ยวครั้งที่ 1` แล้ว
    แต่หน้าจอเกมยังอยู่ที่ Life Jobs (บางครั้งมี tooltip ไอเทมเปิดค้างอยู่) จนผู้ใช้ต้องกดหยุดเอง
  - สาเหตุ:
    1. หลัง tap ไอเทม บอทกด `start` ต่อทันทีโดยไม่รอ `item_tap_delay` ให้ panel/tooltip ของเกมเปิดเสร็จ
       ทำให้ tap `start` ถูกเกมเมิน
    2. เมื่อ `attempt_active == true` และยังเห็น `start` บนจอ (`left_start_screen == false`)
       ลูปเดิมวน `sleep 0.2; continue` ตลอดไปโดยไม่ลองกด `start` ซ้ำอีกเลย
  - แก้ใน `src/harvest/logic.cpp`:
    - หลัง tap ไอเทม ตั้ง cooldown ของ `start` เพิ่มเป็น `item_tap_delay` (ให้ UI นิ่งก่อน)
    - ถ้าปุ่ม `start` ยังอยู่หลังพ้นเวลา `max(0.5s, start_cooldown)` ให้ log warning
      `ปุ่มเริ่มยังแสดงอยู่หลังกด -> ลองกดเริ่มเก็บเกี่ยวซ้ำ (รอบที่ N)` แล้วกด `start` ซ้ำ
      โดยไม่เพิ่ม `cycles` และไม่ tap ไอเทมซ้ำ
  - เทสต์: `tests/test_harvest_mode.cpp` — `Harvest loop: retries start tap when start screen does not change`
  - หมายเหตุ: Python reference (`D:\project\hail-hydra\modes\harvest\logic.py`) ยังมีบั๊กเดิมตาม SPEC §1.4 (ไม่ได้แก้ไฟล์ reference)

- **2026-12-30 — บอทเลือก item ผิด/ไม่เลือกตาม config และตั้งจำนวนรวบรวมแค่ 1 ครั้ง**
  - อาการ 1: ตั้ง `selected_item` เป็น `collect/herb_02` แต่ log ไปกด `start` ด้วย item เดิมที่ถูกเลือกอยู่
  - สาเหตุ 1: template `items/<category>/<item>.png` ถูกแคปจากไอคอน preview ขนาด 95x95
    ไม่ใช่ช่อง item ใน grid ที่เล็กกว่า ทำให้ match เฉพาะ preview ของ item ที่เลือกอยู่
    และโค้ดเดิมยังกด `start` ต่อแม้หา item เป้าหมายไม่เจอ
  - แก้ 1:
    - เพิ่ม `Vision::find_scaled()` (resize template ก่อน match) และ `HarvestVision::find_scaled()`
    - `HarvestBot::_h_find_item()` ค้น item แบบ scaled (0.86/0.88/0.90) ในบริเวณ grid
      (`12–42%` ความกว้าง, `17–80%` ความสูง) ก่อน แล้วจึง fallback ไป `_h_find()`
    - ถ้ายังไม่เจอ item เป้าหมาย **ห้ามกด start** และ log warning รอจนเลือก item ได้ก่อน
  - อาการ 2: popup ยืนยันรวบรวมมีช่องจำนวนครั้ง (`- 1 +`) แต่บอทกดยืนยันที่จำนวน 1 ทุกครั้ง
  - แก้ 2: เมื่อเจอ `nav/confirm_gather` บอทจะกดปุ่ม `+` (ตำแหน่งอ้างอิงจาก match ของปุ่มยืนยัน)
    จนปุ่มเป็นสีเทา/disabled ซึ่งคือจำนวนสูงสุดที่ Vitality เหลือแบบหารลงตัว
    (เช่น `10/420` → ปุ่ม `+` ถึง 42) แล้วจึงกดยืนยัน
  - เทสต์:
    - `tests/test_harvest_mode.cpp` — `Harvest loop: does not press start before configured item is selected`
    - `tests/test_vision.cpp` — `Vision find_scaled resizes template before matching`

- **2026-12-30 — เริ่มงานใหม่ขณะตัวละครยืนอยู่ที่จุดเก็บเกี่ยว บอทไม่ย้อนไปเลือก item ที่ Life Jobs**
  - อาการ: กดเริ่ม harvest ใหม่ตอนอยู่ในเกมแล้ว (ยังยืนอยู่ที่จุดเก็บเกี่ยว) log จะเข้า
    `tap nav/gather_prompt` → `tap nav/confirm_gather` ทันทีทั้งที่ `cycles = 0`
    ไม่ย้อนไปเปิดเมนู → Life Jobs → เลือก item ตาม config
  - สาเหตุ: handler ของ `gather_prompt` / `confirm_gather` ทำงานแม้ `attempt_active == false`
    ทำให้ prompt ที่ค้างอยู่บนแปลงถูกตีความเป็นงาน harvest ใหม่
  - แก้: ประมวลผล `gather_prompt` / `confirm_gather` เฉพาะตอน `attempt_active == true`
    (หลังกด `start` จาก Life Jobs แล้วเท่านั้น) ช่วงก่อนเริ่มจะเดินเส้นทาง
    `menu_open → life_jobs → tab → item → start` ตามปกติ
  - เทสต์: `tests/test_harvest_mode.cpp` — `Harvest loop: ignores field gather prompt before selecting item from Life Jobs`

- **2026-12-30 — กด `start` แล้วบอทกด `gather_prompt` ทันทีระหว่างตัวละครยังเดินไปจุดเก็บเกี่ยว**
  - อาการ: log มี `tap nav/start_collect` แล้วอีก 1 วินาทีมี `tap nav/gather_prompt` ทันที
    ทั้งที่ตัวละครยังเดินอยู่ (template เป็นป้ายลอยในโลกซึ่งเห็นได้ระหว่างเดิน)
  - แก้: หลังกด `start` บอทจะรอก่อนจะแตะ `gather_prompt` ครั้งแรกของรอบ:
    - เว้นช่วง walk grace ตาม `start_cooldown` (ค่าเริ่มต้น 3 วิ)
    - ต้องเห็นตำแหน่ง match ของ `gather_prompt` นิ่งติดกัน 3 เฟรม (ขยับไม่เกิน 16px)
    - มี fallback 8 วิ กันกรณีป้ายหลายอันกระโดดไปมา ไม่ให้ลูปค้าง
    - หลังแตะ `gather_prompt` ครั้งแรกแล้ว รอบเก็บถัดไประหว่าง attempt เดิมไม่ต้องรอ stabilization ซ้ำ
  - เทสต์: ปรับ `tests/test_harvest_mode.cpp` ให้ `gather_prompt` ปรากฏต่อเนื่องก่อนถูกแตะ

- **2026-12-30 — `nav/gather_prompt` จับป้ายไอเทมอื่นไม่ได้ (เช่น สมุนไพรสีขาว) ทำให้บอทไม่เก็บ**
  - อาการ: เลือก `collect/herb_02` แล้วกดเริ่ม บอทเดินถึงจุดแต่ไม่มี `tap nav/gather_prompt`
    เพราะ template เดิมเป็นภาพป้าย Green Herb (ใบเขียว) ทั้งก้อน ได้คะแนนเพียง ~0.74 (< 0.85)
  - แก้: ใช้ template เฉพาะ **กรอบสีทองด้านซ้ายของป้าย** (ครอป 14x44 จากคอลัมน์ซ้ายสุดของ template เดิม)
    ทำให้ไม่ผูกกับไอคอน/ชื่อไอเทม — ทดสอบได้คะแนน ~0.94 กับป้ายสมุนไพรสีขาว และ 1.00 กับป้าย Green Herb
  - เก็บเป็น override ใน `resources/harvest_templates/nav/gather_prompt.png` และอัปเดต
    `scripts/sync-assets.ps1` ให้คัดลอกทับ `dist/modes/harvest/templates` ตอน sync/package
    (ไม่แก้ไฟล์ reference `D:\project\hail-hydra`)
  - เทสต์: `tests/test_template_health.cpp` — `template health: gather_prompt golden frame matches multiple item labels`
    (ใช้ fixture `tests/fixtures/screenshots/gather_prompt_white_herb.png` + `harvest_after_confirm.png`)
    - ปรับ threshold ของ `nav/gather_prompt.json` เป็น `0.75` เพราะฉากหิมะกรอบทองได้ ~0.81 (เดิม 0.85 ทำให้ไม่กดเก็บ)
    - ลด `kMaxGlyphError` เป็น 45 และเพิ่ม fixture `gather_prompt_snow_herb.png` ในเทสต์
    - เปลี่ยน override `nav/menu_open.png` เป็น template เดียวกับ `menu_open_btn` + sidecar region/threshold เดิม
      เพราะ template เดิมใน harvest ได้คะแนนเพียง ~0.82 ในฉากหิมะ (threshold 0.82 พอดี) ทำให้บอทยืนนิ่งเป็นนาทีก่อนกดเมนู

- **2026-12-30 — template กรอบทองไป match ป้ายไอเทมอื่นที่อยู่ใกล้เคียง แล้วบอทกดผิดป้าย**
  - อาการ: ในบริเวณเดียวกันมีหลายป้ายลอย เช่น `สมุนไพรสีขาว` กับ `แร่ EnhanceLv.1`
    ทำให้ `find` ตัวเดียวเลือกป้ายอื่นตามคะแนนกรอบทอง
  - แก้:
    - เปลี่ยนการหาป้ายจาก `find` เป็น `find_all` (`HarvestVision::find_all` / `Vision::find_all`) เพื่อได้ candidate ทุกป้าย
    - สร้าง **glyph ไอคอนไอเทม** 26 แบบจาก template `items/**` โดยลบพื้นหลังการ์ดสีฟ้า/สีเทาออก
      เก็บใน `resources/harvest_templates/label_icons/<category>/<name>.png`
    - เพิ่ม `Vision::glyph_error()` วัดค่าเฉลี่ยผลต่างสี (0–255) ของ glyph ในบริเวณป้ายแต่ละ candidate
      แล้วเลือกเฉพาะป้ายที่ error ≤ 52 และต่ำสุด (ทดสอบจริง: herb_02 ~39 vs ป้าย herb_01 ~59–67)
    - ถ้าเจอป้ายกรอบทองแต่ไม่มีป้ายของ item ที่เลือก จะข้ามและ log warning
      `พบป้าย gather_prompt N ป้าย แต่ไม่ใช่ของ '...' (ข้ามป้ายไอเทมอื่น)`
  - เทสต์:
    - `tests/test_harvest_mode.cpp` — เลือกป้ายที่ glyph ตรงกับ item และไม่กดป้ายที่ผิด
    - `tests/test_template_health.cpp` — `gather label glyph matching identifies the selected item`

- **2026-12-30 — หลังยืนยันจำนวนรวบรวมสูงสุด ให้รอ auto-gather เงียบๆ จน Vitality เหลือน้อยกว่าค่าใช้ต่อครั้ง**
  - อาการ: หลังกดยืนยัน (`รวบรวม`) เกมจะเก็บเกี่ยวอัตโนมัติเองหลายรอบ แต่บอทยังวนไปกด `gather_prompt` / `confirm_gather` ระหว่างนั้น
  - แก้:
    - เพิ่ม `HarvestOcr` seam + ส่ง `OcrEngine` จาก worker เข้า `HarvestBot`
    - ตอนเจอ popup ยืนยัน อ่านบรรทัด `ใช้ Vitality: <cost>/<remain>` ด้วย OCR เพื่อเก็บค่าใช้ Vitality ต่อการเก็บ 1 ครั้ง
    - หลังกดยืนยัน ให้เข้าสถานะ `auto_gathering` และ **ไม่กดอะไรเลย** (ข้าม prompt/confirm/popup ทั้งหมด) จนกว่า OCR HUD `Vitality ที่เหลือ: N` จะได้ `N < cost`
    - เมื่อ Vitality ไม่พอแล้ว log `Vitality เหลือ N < ค่าใช้ต่อครั้ง C -> จบการเก็บเกี่ยวอัตโนมัติ` และหยุดงาน harvest
  - เทสต์: `tests/test_harvest_mode.cpp` — `Harvest loop: waits without tapping until Vitality is below per-gather cost`

- **2026-12-30 — GUI log Harvest หายระหว่าง worker ทำงาน แล้วกลับมาเมื่อกดหยุด**
  - อาการ: กดเริ่ม Harvest แล้วช่อง log ว่าง/หายไปตลอดที่ worker รัน พอกดหยุด log จึงกลับมา
  - สาเหตุ: worker เปิดไฟล์ log ค้างไว้ (`_wfopen_s`) และ GUI อ่านไฟล์ด้วย `_wfopen_s` อีกprocess
    ทำให้เปิดไฟล์ร่วมกันไม่ได้; ตอน worker สร้างไฟล์วันใหม่ที่ยังว่าง GUI อ่านได้ค่าว่างแล้ว `set_log("")`
    หลัง worker เขียนต่อ GUI อ่านไม่ได้จนกว่า worker จะปิดไฟล์
  - แก้:
    - เปิดไฟล์ log/อ่านไฟล์ด้วย `_wfsopen(..., _SH_DENYNO)` ใน `core::Logger` และ `core::read_file_bytes`
    - `HarvestController::poll_log()` อัปเดต signature หลังอ่านสำเร็จเท่านั้น และไม่ล้าง log เดิมถ้าไฟล์ยังว่าง
  - เทสต์: `tests/test_core.cpp` — `Logger file stays readable while open (GUI live harvest log)`

- **2026-12-30 — Vitality เก็บเกี่ยวหมดแล้วให้เปลี่ยนบัญชี/id ต่อเหมือน Quest**
  - อาการ: เมื่อ Vitality เหลือน้อยกว่าค่าใช้ต่อครั้ง บอทหยุดทำงานทันที ไม่เปลี่ยนไปบัญชีถัดไป
  - แก้:
    - `HarvestBot` เก็บ flag `vitality_exhausted()` เมื่อจบเพราะ Vitality ไม่พอ (หรือกลับหน้า Life Jobs หลัง auto-gather)
    - `harvest-worker` วนหลายบัญชี: เมื่อ `vitality_exhausted()` จะเรียก `RagnarokBot::start_account_switch(nullopt, "harvest_vitality")`
      บน Harvest accounts/state (`modes/harvest/accounts.*`, `modes/harvest/state.json`) แล้วรัน `task_login` ต่อจนเข้าบัญชีใหม่สำเร็จ จากนั้นเริ่ม `task_harvest` รอบใหม่
    - `RagnarokBot::task_login` รองรับการ resume switch ที่ค้างอยู่ (`login_started = _switch_phase.has_value()`)
      ไม่ return ทันทีเพราะหน้าจอยังเป็น in-game
    - ถ้าไม่มีบัญชีถัดไป จะจบ worker ตามปกติ (เหมือน Quest เมื่อครบทุกบัญชี)
    - ตรวจ Vitality ที่ HUD ระหว่าง attempt ด้วย: ถ้า Vitality < ค่าใช้ต่อครั้งตั้งแต่ต้น (เช่น เริ่มตอนแต้ม 0/1)
      จะ mark `vitality_exhausted_` แล้วสลับบัญชีทันที ไม่รอให้กด start สำเร็จหรือเปิด popup
      - OCR HUD จะรับเฉพาะบรรทัดที่มีคำว่า `Vitality`/`vit`/`เหลือ` เท่านั้น (กันตัวเลขอื่นเช่น `4/14` หน้า Life Jobs ถูกอ่านเป็นแต้ม)
      - จะเริ่มเช็คหลังออกจากหน้า Life Jobs (`!start_m`) และพ้น walk grace (`start_cooldown`) แล้วเท่านั้น
    - กรณี start แล้วกลับหน้า Life Jobs โดยไม่เคยยืนยันการเก็บเลย (`!attempt_had_confirm`) ถือว่าหมดแต้มและสลับบัญชีเช่นกัน
    - `RagnarokBot::handle_return_to_login()` ปิดหน้าจอย่อยที่ค้างอยู่ (เช่น Life Jobs) ด้วย template `generic_back_arrow`
      ก่อนไปเปิดเมนู ≡ เพื่อ logout; เดิมจะค้างเงียบๆ อยู่หน้า Life Jobs เพราะไม่เจอ `menu_open_btn`
    - ปิด notice/event popup ในโหมด Harvest เหมือน Quest: เช็ค `handle_popups` ก่อน `handle_login_flow`
      ใน `task_login`, ก่อนเริ่ม処理หน้า Life Jobs ตอน `attempt_active == false`, และระหว่าง `auto_gathering`
      (notice X ของหน้าประกาศใช้ template `popup_close` เดิมได้)
    - ลำดับใน `task_login`: เรียก `handle_return_to_login` ก่อน `handle_popups` เพื่อให้ปุ่ม `logout_confirm_btn` ("ยืนยัน")
      ถูกกดก่อน — สำคัญเพราะปุ่ม X ของกล่องยืนยันออกเกมก็ match `popup_close` เหมือนกัน
      (เคยทำให้บอทกดปิดกล่องยืนยันแล้ววนกลับมาเปิดใหม่ไม่จบ)
    - เพิ่ม guard 2 วินาทีหลังแตะเปิดเมนู ≡ / ปุ่มตั้งค่า / fallback เปิดเมนูใน `handle_return_to_login`
      กันแทปซ้ำระหว่าง animation เมนูยังเปิดไม่เสร็จ (เดิมสลับเปิด-ปิดเมนูวนไม่จบทำให้เปลี่ยน id ไม่ได้)
    - `task_login` ตรวจ first-run เหมือน `task_quest`: ถ้า Harvest state ถูกรีเซ็ต/ยังไม่มี (`current_index < 0`)
      และมีบัญชี Harvest อยู่ จะเรียก `start_account_switch(0, "first_run")` ทันทีแม้เกมจะอยู่ในเกมแล้ว
      เพื่อ logout แล้วเริ่มบัญชี #1 ใหม่
    - เมื่อ Vitality หมด ให้เรียก `RagnarokBot::mark_current_account_done("harvest_done")` เพิ่ม id ปัจจุบันลง `done_ids`
      ก่อนสลับบัญชี ทำให้ GUI แท็บ Accounts อัปเดตสถานะ "เสร็จแล้ว" และแถบความคืบหน้าอัปเดตเหมือน Quest
  - เทสต์:
    - `tests/test_harvest_mode.cpp` — ตรวจ `vitality_exhausted()` หลัง Vitality หมด + `Harvest loop: detects already exhausted Vitality right after start`
    - `tests/test_automation_login_layout.cpp` — สลับจาก `harv_id` ไป `next_id` แล้ว login ต่อสำเร็จโดยไม่แตะ state/accounts ของ Quest
      + `harvest login reset state starts again from account #1 even when in game`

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

## Behavioural deviations (Phase 3 — automation engine)

| # | จุด | Python | C++ | เหตุผล | สถานะ |
|---|---|---|---|---|---|
| 2 | `run`/`switch` กด Ctrl+C | `KeyboardInterrupt` ถูก raise กลาง task, `run_loop` จับแล้ว log `ได้รับ Ctrl+C — กำลังหยุด...`, main พิมพ์ `\nหยุดแล้ว` และ return 130 | `SetConsoleCtrlHandler` เรียก `bot.request_stop()` (`running=false`, `_stop_requested=true`); task จบที่จุดตรวจ stop ถัดไป (เหมือนปุ่มหยุด GUI) แล้ว CLI log `ได้รับ Ctrl+C — กำลังหยุด...`, พิมพ์ `\nหยุดแล้ว`, return 130 | C++ ไม่มี asynchronous exception; ต้องให้ `request_stop()` หยุดได้ภายใน ~0.1 วิเหมือน GUI | แตกต่างเล็กน้อย: อาจมี log `จบ task_quest (วนไป N รอบ)` ก่อนบรรทัด Ctrl+C; คำสั่ง device ที่บล็อกอยู่ (เช่น adb.exe) และ `time.sleep` ตรง ๆ จบไม่ทันทีเหมือน Python เช่นกัน |
| 3 | ตัวเลขสุ่ม jitter (`tap_at`, quest click, `sleep_human`) | `random` module (global MT19937 seeded โดย OS) | `std::mt19937` seeded ด้วย `std::random_device` (หรือ seed ที่ส่งเข้า constructor สำหรับเทสต์) | SPEC §3.1 ระบุ mt19937; ช่วงค่า/การกระจายเหมือนกัน แต่ลำดับค่าที่ได้ไม่ตรงกันแบบ bit-for-bit | ตั้งใจ (ค่า jitter ±4/±3, ±6/±4 และ uniform range เดียวกัน) |
| 4 | state.json ค่าผิดรูปแบบ (เช่น `current_index: null`) | `int(None)` raises `TypeError` (หลุดออกจาก main) | `json_to_int` throw `std::invalid_argument` (main จับเป็น `std::exception` → `❌ ...`, exit 1) | C++ exception model; state ที่ถูกต้องเหมือนกันทุกประการ | ขอบเขตข้อผิดพลาดเท่านั้น |
| 5 | `_load_state()` / `_save_state()` | `bot.state.load_state()` / `update_state(**changes)` | `hail_hydra::load_state()` / `update_state(Json)` (atomic write + `updated_at` เหมือนกัน) | ใช้ core ที่เทสต์แล้ว | ตรงกัน |

### Verification notes (Phase 3)

- `RagnarokBot` ใช้ interface `IBotDevice` / `IBotVision` / `IBotOcr` (`src/bot/interfaces.h`); production ใช้ adapter ครอบ `MumuDevice` / `Vision` / `OcrEngine` ตัวจริง (default config = process ADB + PowerShell OCR + match_threads 1 + foreground_cache_ms 0)
- handler ทั้งหมดถูกย้ายครบทุกตัวตามลำดับ `task_quest` ใน `SPEC.md` §3.4 และ burst order; เทสต์ replay/order ตรวจลำดับ query ของ handler รวมถึง priority death > interrupt ในลูปหลัก และ interrupt > death ใน burst
- ค่าคงที่ทั้งหมด 155 ตัวจาก `automation.py` lines 24–324 อยู่ใน `src/bot/constants.h` ชื่อเดิมทุกตัว
- `sleep_human`/`sleep_plain` มี hook สำหรับเทสต์ (`sleep_human_override`, `sleep_plain_override`) ค่าเริ่มต้นเป็น sleep จริงตามปกติ

## Behavioural deviations (Phase 5 — GUI)

GUI ถูกพอร์ตด้วย Dear ImGui + Win32 + Direct3D 11 ตาม `SPEC.md` §3.8 (แทน Tkinter/Pillow)
ตรรกะฟอร์ม/บัญชี/ล็อก/สถานะ/เฮเวสต์ถูกแยกไว้ใน `src/gui/settings_form.*`, `gui_core.*`,
`gui_backend.*`, `harvest_controller.*` และมีเทสต์ doctest (`tests/test_gui_flow.cpp`)
โดยไม่ต้องเปิดหน้าต่าง

| # | จุด | Python (gui.py) | C++ | เหตุผล | สถานะ |
|---|---|---|---|---|---|
| G1 | เครื่องมือ GUI / ฟอนต์ / ภาพ | Tkinter + ttk + Pillow (`ImageTk`) | Dear ImGui 1.93 + Win32 + D3D11; ฟอนต์ Leelawadee UI (`LeelawAT.ttf`/`leelawui.ttf`, fallback `tahoma.ttf`) ขนาด 18 (+ merge Tahoma/Segoe UI Symbol สำหรับ ▶ ■ ● ↑ ↓) | `SPEC.md` §3.8 กำหนด ImGui + D3D11 | ทำแล้ว |
| G2 | กล่องข้อความยืนยัน/แจ้งเตือน | `tkinter.messagebox` (blocks, synchronous) | `Win32Dialogs` ใช้ `MessageBoxW` (blocks, synchronous); ฟอร์มเพิ่ม/แก้ไข/ยืนยันลบบัญชีเป็น ImGui modal | แทน Tk messagebox ด้วย Win32; คงลำดับ/ข้อความไทยเดิม; เทสต์ใช้ `DialogHost` จำลอง | ทำแล้ว |
| G3 | ปุ่ม/แท็บ/โมดัลบัญชี | Tk Notebook + Toplevel dialog | ปุ่มแท็บวาดเอง (สไตล์มืดเดิม) + `BeginPopupModal` สำหรับเพิ่ม/แก้ไข/ยืนยันลบ | ImGui ไม่มี Notebook/Toplevel; พฤติกรรม/ข้อความเหมือนเดิม | ทำแล้ว |
| G4 | แท็บ Quest: เลือก task | GUI เดิม hardcode `quest`; CLI/SPEC เดิมมี `quest`/`farm` | **ลบโหมด `farm` ออกทั้งหมดตามคำสั่งผู้ใช้**: ไม่มี radio `quest`/`farm` ใน GUI (รัน `quest` อย่างเดียว), `hail-hydra run --task farm` เป็น usage error exit 2, `RagnarokBot::run_loop("farm")` throw `std::invalid_argument`; `--task quest` ยังใช้ได้ | ผู้ใช้ต้องการให้เหลือโหมด Quest เดียว (farm เป็นเพียงลูปตัวอย่างที่ template ไม่ครบ) | ทำแล้ว |
| G5 | แท็บ Quest: preview ภาพหน้าจอ + สลับบัญชี | preview อยู่เฉพาะแท็บเครื่องมือ (อัปเดตเมื่อกดแคปหน้าจอ) | Phase 5 เคยเพิ่ม preview ทั้งแท็บหลัก/เครื่องมือ แต่ **ภายหลังลบ preview ออกจาก GUI ทั้งชุด** (ดูหัวข้อ Multi-instance / lightweight GUI ด้านล่าง) — เหลือแค่ปุ่ม combo สลับบัญชีในแท็บ Quest | ลด RAM/VRAM/งาน UI ต่อหน้าต่างเมื่อเปิดหลาย GUI instance | ลบแล้ว |
| G6 | ฟิลด์ settings | 17 ฟิลด์ตาม `SETTINGS_SPEC` | เพิ่ม `templates_dir`, `screenshots_dir`, `logs_dir` (กลุ่ม "โฟลเดอร์ไฟล์") และคีย์ออปชัน `adb_transport`, `foreground_cache_ms`, `match_threads`, `ocr_backend` (กลุ่ม "ตัวเลือกเสริม") + validation ไทย (`auto/socket/process`, `auto/winrt/powershell`, ค่าติดลบ) | `SPEC.md` §5 และข้อกำหนด Phase 5 ให้ครบทุกคีย์ `Config` | ทำแล้ว |
| G7 | ค่า int เกิน 32-bit ในฟอร์ม settings | Python `int` ไม่จำกัดขนาด | ฟอร์มตอบ error `<label>: ค่าเกินขอบเขตที่รองรับ` | ฟิลด์ `Config` เป็น `int` 32-bit | ทำแล้ว |
| G8 | แท็บ Harvest: ฟิลด์และปุ่มบันทึก | มีเฉพาะ instance, adb_port, continuous/max_cycles (บันทึกตอนเลือกไอเทม/กดเริ่ม) | เพิ่มฟิลด์ `detect_interval`, `start_cooldown`, `item_tap_delay`, `nav_delay`, `confirm_delay` และปุ่ม "บันทึกการตั้งค่า" (ยังบันทึกตอนเลือกไอเทม/กดเริ่มเหมือนเดิม) | ข้อกำหนด Phase 5 ให้แก้ timing ใน `modes/harvest/config.json` ได้ครบ | ทำแล้ว |
| G9 | คำสั่ง spawn harvest worker | `hail-hydra-harvest.exe` (frozen) หรือ `python harvest_worker.py` | `<โฟลเดอร์ exe>\hail-hydra.exe harvest-worker` (cwd = โฟลเดอร์ exe) | exe เดียวตาม `SPEC.md` §2.1/§3.6; ไฟล์ IPC (`config.json`/`status.json`/`stop.flag`/`worker.pid`) เหมือนเดิม | ทำแล้ว |
| G10 | ข้อความ missing template ในแท็บ Harvest | แนะนำ `python -m modes.harvest.pick ...` | คงข้อความเดิมทุกตัวอักษร (ไม่แก้ hint เป็น `hail-hydra harvest-pick`) | รักษาข้อความ/พฤติกรรมเดิมตาม §1.4 | คงเดิม (quirk) |
| G11 | ไอคอนไอเทม Harvest | `_MEIPASS/assets/harvest/icons/<rel>` หรือ `ROOT/assets/harvest/icons/<rel>` หรือ repo `assets/harvest/icons/<rel>` | หา `root/assets/harvest/icons/<rel>`, `root/modes/harvest/icons/<rel>`, แล้ว fallback `D:\project\hail-hydra\assets\harvest\icons\<rel>` (dev reference) | assets ใน dist อยู่ `assets/harvest/icons`; fallback ช่วยรันจาก build โดยไม่มี assets | ทำแล้ว |
| G12 | เปิด Notepad แก้ accounts | spawn `notepad.exe`, log บอกให้กด "โหลดใหม่" | spawn `notepad.exe` เหมือนเดิม + thread รอ process ปิดแล้วโหลด accounts ใหม่ให้อัตโนมัติ (ถ้าไม่มี dirty) | ข้อกำหนด Phase 5 ("reload after close") | ทำแล้ว |
| G13 | เตือนก่อนสลับแท็บออกจากแท็บบัญชี | ไม่มี | ถ้า `accounts_dirty` จะถามยืนยันก่อนออกจากแท็บบัญชี | ข้อกำหนด Phase 5 ("dirty flag + warn before exit/switch tab") | ทำแล้ว |
| G14 | รูปแบบไฟล์ log ของ GUI | `%(asctime)s %(levelname)s %(message)s` (ไม่มีชื่อ logger) | ใช้ `core::Logger` เดิม: `YYYY-MM-DD HH:MM:SS LEVEL name message` | ใช้ logger กลางของโปรเจกต์ (SPEC §3.1); log view ตัดชื่อ logger และจัดรูปแบบ `HH:MM:SS  LEVEL    message` เหมือน Python | ทำแล้ว |
| G15 | ข้อความ log prune screenshots จากแท็บเครื่องมือ | `gui.py prune_screenshots` log "ลบภาพหน้าจอเก่าแล้ว ..." | เรียก `core::prune_screenshots()` ซึ่ง log "ลบภาพเก่าใน screenshots/ แล้ว ..." | ใช้ API กลางที่เทสต์แล้ว (SPEC §3.1/§8) | ทำแล้ว |
| G16 | DEBUG log ใน GUI | logger ระดับ INFO กรอง debug ทิ้ง | `core::Logger` ส่งทุก level; log view แสดง DEBUG เป็นสี INFO | พฤติกรรมของ `core::Logger` เดิม | ทำแล้ว |
| G17 | DPI / ขนาดหน้าต่าง | `SetProcessDpiAwareness(1)`, geometry 1080x780 | `ImGui_ImplWin32_EnableDpiAwareness()`, 1200x800 (คูณ dpi scale), ฟอนต์ 18 px × dpi scale, style scale ตาม dpi | ข้อกำหนด Phase 5 (1200x800) | ทำแล้ว |
| G18 | Error handling ตอน `on_start`/`on_tool_switch_account` อ่าน `config.json` ไม่ได้ | exception หลุดเข้า Tk callback (พิมพ์ traceback) | แสดง dialog "เริ่มบอทไม่สำเร็จ" พร้อมข้อความ error | C++ ต้องจับ exception ไม่ให้ crash | ทำแล้ว |
| G19 | `HarvestController.start` ปิด handle เดิม | Python `Popen` เดิมถูก GC | ปิด `HANDLE` ของ worker ที่จบแล้วก่อน spawn ใหม่ | กัน handle leak บน Windows | ทำแล้ว |

### Verification notes (Phase 5)

- `GuiCore` / `HarvestController` / `settings_form` อยู่ใน `hail_hydra_core` และเทสต์ด้วย `tests/test_gui_flow.cpp` (fake bot/tool backend + `DialogHost` จำลอง + temp app root) ครอบคลุม flow เดิมจาก `tests/test_gui_flow.py`: start/stop, cycles mode, invalid cycles, switch account, accounts edit/save roundtrip, cannot save empty, tool reset-state worker, controls locked while running, plus settings form/validation/optional keys, log formatting, state text, harvest form/status/controller
- ปิดหน้าต่าง: ถ้าบอทรันอยู่ถามยืนยัน -> `request_stop()` -> รอ worker สูงสุด 8 วิ (UI ยังวาดเฟรม "กำลังหยุดก่อนปิดหน้าต่าง..." ได้) -> ถามบันทึก accounts ที่ค้าง -> `HarvestController.shutdown()` เขียน `stop.flag` รอ worker สูงสุด 4 วิแล้วจึง `TerminateProcess` -> ทำลาย texture/ImGui/D3D11; ถ้ามี worker/tool thread ค้างเกินกำหนดจะ detach แล้วออกทันที (`_Exit`) เพื่อไม่ให้ hang ตอนปิด
- smoke test (manual/headless): เปิด `dist\hail-hydra-gui.exe` หน้าต่าง 1200x800 ปิดด้วย `WM_CLOSE` ออก exit code 0; สลับดูครบ 5 แท็บ; เปิด modal เพิ่มบัญชี; ฟอนต์ไทย+สัญลักษณ์แสดงครบ; ไม่มี ImGui error overlay
- ปุ่มเริ่ม Harvest ที่ไม่มี template จะขึ้นกล่องคำเตือนตามข้อความ Python; worker จริงถูก spawn เป็น process แยก (`hail-hydra.exe harvest-worker`) และสื่อสารผ่านไฟล์ IPC เดิม

## Behavioural deviations (Phase 6 — performance tuning)

ตาม `SPEC.md` §1.4/§5/§9 Phase 6 เปลี่ยน **เฉพาะค่าเริ่มต้นและ optimization** โดยทุกอย่าง
ย้อนกลับได้ด้วยคีย์ config และ legacy behaviour ยังทำงานเหมือนเดิม:

| # | จุด | Python / Phase 0–5 | Phase 6 (default) | Legacy / guard |
|---|---|---|---|---|
| P6-1 | ค่าเริ่มต้น config | `adb_transport="process"`, `match_threads=1`, `ocr_backend="powershell"`, `foreground_cache_ms=0` | `adb_transport="auto"`, `match_threads=0` (auto), `ocr_backend="auto"`, `foreground_cache_ms=0` | ใส่ค่า legacy เดิมใน `config.json` ได้ทันที (`process`/`1`/`powershell`); `dist\config.json` ที่ไม่มีคีย์ใหม่จะได้ค่า target defaults; `scripts\sync-assets.ps1` สร้างคีย์ทั้ง 4 แล้ว |
| P6-2 | ADB transport (`MumuDevice`) | spawn `adb.exe` ทุกคำสั่ง รวม `connect`/`devices` | `auto`: socket (`AdbClient`) สำหรับ `shell`, `exec:screencap` (raw), `host:connect`, `host:disconnect`, `host:devices`; ถ้า socket ล้มเหลวต่อคำสั่ง fallback `adb.exe`; ถ้าต่อ ADB server ไม่ได้ลอง `adb.exe start-server` ครั้งเดียว; `reconnect()` reset สถานะ socket | `"process"` = `adb.exe` ทั้งหมดเหมือน Python; `"socket"` = ไม่ fallback สำหรับคำสั่งที่รองรับ (โยน `DeviceError`); `pull` และ `exec-out screencap -p` ยังใช้ `adb.exe`; transient error ยัง retry 3 ครั้ง + reconnect เหมือนเดิม; ทดสอบ socket/auto/process ด้วย fake ADB TCP server + `tests\fake_adb.exe` |
| P6-3 | Vision frame cache | ไม่มี cache (สแกนใหม่ทุกครั้ง) | `match_threads != 1` เปิด per-frame cache ของ `find(name, effective_threshold, resolved_region)` + `exists(name)`; key ใช้ชื่อ + threshold จริง (bits) + region จริง; invalidate ทุกครั้งที่ `RagnarokBot::grab()` เรียก `Vision::set_frame(screen)` และอัตโนมัติเมื่อ `cv::Mat` เป็น buffer/ขนาด/type/step คนใหม่ (เก็บ ref เฟรมไว้กัน allocator reuse); `match_threads=1` ปิด cache | ผลลัพธ์ `Match`/`std::nullopt` เหมือนเดิมทุก field (ทดสอบ legacy vs optimized บน golden fixtures + CLI `find --source`); ข้อจำกัด: ถ้าแก้ pixel ใน `cv::Mat` เดิมในที่เดิมต้องเรียก `set_frame(screen)` เอง |
| P6-4 | Vision batch matching / preload | วน `names` ตามลำดับแบบ serial | `find_any` คำนวณ template บน thread pool (`workers = min(8, hw_threads)` เมื่อ `match_threads=0`, `N` เมื่อ `>1`) แต่คืนตัวแรกตามลำดับ `names` เสมอ; `preload_async` โหลด template ล่วงหน้าบน background thread (thread-safe load cache) ตอนเริ่ม engine; handler loop ที่วน template list เปลี่ยนมาเรียก `find_any` | `match_threads=1` = loop serial เดิม + ไม่ preload + ไม่ cache; ลำดับ handler/priority/log/side effect ไม่เปลี่ยน; handler ที่มี side effect ยังรัน serial; `IBotVision` มี default `find_any`/`begin_frame` เป็น loop เดิม/no-op สำหรับ fake/legacy |
| P6-5 | Foreground cache | เช็ค `foreground_package()` ทุกครั้ง | implement cache ตาม TTL `foreground_cache_ms` แต่ **default 0 = ปิด** (ยังไม่เปิดใช้เพราะยังไม่พิสูจน์ว่าจำเป็น/ปลอดภัยพอ); ถ้าเปิดใช้ จะ invalidate ทันทีหลัง `start_app()` (`_handle_not_game_foreground`, `_restart_game`), `force-stop`, `start_account_switch`, `_finish_account_switch`, `_do_login_inputs` (phase เปลี่ยน), `handle_return_to_login`, และหลัง `reconnect`/`launch` ใน `run_loop` | `0` = พฤติกรรมเดียวกับ Python; test ครอบ TTL, expiry, invalidation หลัง start_app/return_to_login, default off |
| P6-6 | OCR default | `"powershell"` (spawn `powershell.exe -File bot\ocr.ps1`) | `"auto"` = WinRT in-process ก่อน แล้ว fallback `ocr.ps1` เมื่อสร้าง engine ไม่ได้/error | `"powershell"` ยังเลือกได้และให้ผลเหมือนเดิม; `"winrt"` ใช้ WinRT ตรง; test ยืนยัน WinRT/auto/PowerShell ให้ผลตรงกันทุกบรรทัดบน `login_state.png` |
| P6-7 | CLI `bench` (dev-only) | ไม่มี | เพิ่ม `hail-hydra.exe bench [--runs N] [--json] [--source PATH] [--serial SERIAL]` | ไม่กระทบคำสั่งเดิม; transport benchmark ใช้ `shell echo hi` เป็น proxy (ไม่ส่ง tap/swipe/key/start ไปยังอุปกรณ์/เกม) และข้าม live device benchmark ถ้าไม่มีอุปกรณ์ต่ออยู่ |

### Verification notes (Phase 6)

- `scripts\build.ps1 -Test`: ผ่านทั้งหมด **131 test cases / 2558 assertions** (เพิ่ม `tests\test_phase6.cpp` 5 cases และ ADB socket/auto/process tests 3 cases; `tests\fake_adb.cpp` เป็น helper target)
- Golden parity: `tests\test_phase6.cpp` เปรียบเทียบ `Vision(..., match_threads=1)` (legacy, ไม่มี cache) กับ `Vision(..., match_threads=0)` (optimized) บน `tests\golden\vision_golden.json`: `find`/`find_all`/`find_any` ให้ score/x/y/w/h/ลำดับตรงกันทุกเคส; `test_vision.cpp` golden เดิมรันด้วย optimized default ผ่าน
- `match_threads=1` legacy path ถูกเก็บไว้ตรง ๆ (ไม่เรียก `touch_frame`/cache/preload/pool) และ `IBotVision` default ยังวน `exists` + `find` ตามลำดับเหมือน Python
- CLI parity: รัน `hail-hydra.exe find popup_close --source tests\fixtures\screenshots\evcap_5_08.png` ด้วย config legacy (`process`/`1`/`powershell`) และ optimized (`auto`/`0`/`auto`) ได้ผลเหมือนกันทุกตัวอักษร (`คะแนน 0.989 ที่ x=1160 y=190`, ดู `docs\phase6.md`)
- `docs\phase6.md` บันทึก before/after, ผล bench (`docs\phase6-bench.json`), เปรียบเทียบ SPEC §7.2 และสิ่งที่ยังวัดไม่ได้ (ไม่มี MuMu/อุปกรณ์ต่อในรอบวัด: `shot`/`screenshot` live, full-cycle idle, GUI startup)

### Verification notes (Phase 7 — packaging)

- `scripts\package.ps1` เรียก `sync-assets.ps1 -ForceConfig` เพื่อให้ `dist\config.json` ในแพ็กเกจเป็นค่าเริ่มต้นล่าสุด (มีคีย์ `adb_transport/foreground_cache_ms/match_threads/ocr_backend` ครบ) ไม่ติด config ที่ผู้ใช้แก้ใน `dist\`
- staging ประกอบเฉพาะไฟล์ที่อนุญาต (`hail-hydra.exe`, `hail-hydra-gui.exe`, `Run-Hail-Hydra.bat`, `README.md`, `config.json`, `accounts.example.*`, `bot\ocr.ps1`, `templates\`, `assets\`, `modes\harvest\config.json`, `modes\harvest\templates\`) และลบไฟล์รันไทม์/ข้อมูลส่วนตัวถ้าหลุดเข้ามา
- ตรวจ zip `dist\hail-hydra-cpp-windows-x64.zip`: 393 ไฟล์ ~7.1 MB, ไม่มี `accounts.txt/accounts.json/state.json/logs/screenshots/status.json/worker.pid/stop.flag`; แตกไฟล์ในโฟลเดอร์ temp แล้ว `hail-hydra.exe --help`, `find --source`, `harvest-worker --dry-run` ทำงานได้ (exe เป็น static CRT + static OpenCV ไม่ต้องมี DLL เพิ่ม)

### Multi-instance / lightweight GUI (post-Phase 7, ตามคำสั่งผู้ใช้)

- **ลบ preview ภาพหน้าจอออกจาก GUI ทั้งชุด** (ตั้งใจให้ต่างจาก SPEC §3.8 และ GUI Python): เอา `RagnarokBot::preview_callback` ใน `grab()`, `GuiCore` preview handoff/`set_preview_mat`/`take_preview`, `Texture` preview + `update_preview_texture`/`draw_preview_group`, แผง preview ในแท็บหลัก/เครื่องมือออก — เหตุผล: ลด RAM/VRAM/งาน UI ต่อเฟรมเมื่อเปิด GUI หลายหน้าต่าง; แท็บเครื่องมือยังกด "แคปหน้าจอ" เพื่อเซฟไฟล์ได้ตามเดิม (แสดง path ในผลลัพธ์)
- **ไม่ทำ data-dir ต่อ instance ในโปรแกรม** (ตามคำสั่งผู้ใช้): ผู้ใช้คัดลอกโฟลเดอร์แยกเองต่อจอ และใช้ `config.json` (`instance`, `adb_port`) ที่มีอยู่แล้ว; `--instance`/`--port` ของ CLI ยังใช้ได้เหมือนเดิม
- **ชื่อหน้าต่าง GUI** แสดง `Hail Hydra - Instance N` ตาม `config.instance` (อัปเดตเมื่อบันทึกค่าใหม่) เพื่อแยกหน้าต่างหลายจอ
- **ลดเธรดต่อโปรเซส**: เรียก `cv::setNumThreads(1)` ใน `main_cli.cpp` และ `main_gui.cpp` เพื่อให้ OpenCV internal `parallel_for` เป็น serial — เธรด match ต่อโปรเซสเหลือเท่ากับ `match_threads` ของ Vision เท่านั้น (แนะนำ `match_threads = 2` สำหรับ 4+ จอ; `1` = เบาที่สุด, `0` = auto 8 เธรดเหมือน Phase 6)
- **ประหยัดตอน minimize**: main loop ของ GUI ข้ามการ render เมื่อหน้าต่างถูก minimize (`IsIconic` → `Sleep(50)`)
- **ลด realloc ต่อเฟรมแคปจอ**: `AdbClient::exec_screencap` จอง buffer 8 MB ก่อนอ่าน raw; `run_process` จอง stdout 8 MB เมื่ออ่านแบบ binary (`screencap` ผ่าน process mode)
- เทสต์ GUI flow ปรับจาก "tool screenshot updates preview" เป็นตรวจ result/path อย่างเดียว (ไม่มี preview API แล้ว)
- **แยกแท็บ Quest/Harvest + ลบโหมด farm** (ตามคำสั่งผู้ใช้): GUI เป็นแท็บ 2 ชั้น — แถวบน `Quest | Harvest`, แต่ละโหมดมีแถวย่อย `Quest/Harvest | บัญชี | ตั้งค่า | เครื่องมือ` (จำ subtab แยกกันต่อโหมด; Quest = บอทเดินเควส ใช้ `config.json` ของโฟลเดอร์นั้น; Harvest = harvest worker แยก process/คอนฟิก `modes\harvest\config.json` ทำงานอิสระจาก Quest) — `pending_tab_` ยังเป็น logical page (0 Quest, 1 Harvest, 2 Accounts, 3 Settings, 4 Tools) แล้ว `GuiApp::frame()` map เข้า mode+subtab, หน้า Harvest หลักใช้ log strip เตี้ยเหมือนเดิม; ลบ `task_farm` ออกจาก engine/CLI/GUI ตามที่บันทึกใน G4
