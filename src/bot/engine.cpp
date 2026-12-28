// Port of RagnarokBot engine core from bot/automation.py:
// constructor/state, task_quest, task_farm, run_loop, restart/stuck checks.

#include "bot/engine.h"

#include "bot/bot_util.h"
#include "core/state.h"
#include "core/time_util.h"
#include "device/device_error.h"
#include "device/mumu_device.h"
#include "ocr/ocr.h"
#include "vision/vision.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <exception>
#include <stdexcept>

namespace hail_hydra {

using bot_detail::fmt;
using bot_detail::json_to_int;
using bot_detail::json_truthy;

namespace {

// ------------------------------------------------------------------ real adapters

class MumuDeviceAdapter final : public IBotDevice {
 public:
  explicit MumuDeviceAdapter(MumuDevice& device) : device_(device) {}
  std::string foreground_package() override { return device_.foreground_package(); }
  void tap(int x, int y) override { device_.tap(x, y); }
  void swipe(int x1, int y1, int x2, int y2, int duration_ms) override {
    device_.swipe(x1, y1, x2, y2, duration_ms);
  }
  void input_text(const std::string& text) override { device_.input_text(text); }
  void clear_text() override { device_.clear_text(); }
  std::string shell(const std::string& command, double timeout_sec) override {
    return device_.shell(command, timeout_sec);
  }
  void start_app() override { device_.start_app(); }
  cv::Mat screenshot() override { return device_.screenshot(); }
  bool reconnect(double wait_sec) override { return device_.reconnect(wait_sec); }
  void launch(bool wait, double timeout_sec) override { device_.launch(wait, timeout_sec); }
  std::optional<std::string> serial() const override { return device_.serial(); }

 private:
  MumuDevice& device_;
};

class VisionAdapter final : public IBotVision {
 public:
  explicit VisionAdapter(Vision& vision) : vision_(vision) {}
  bool exists(const std::string& name) override { return vision_.exists(name); }
  std::optional<Match> find(const cv::Mat& screen, const std::string& name,
                            std::optional<double> threshold,
                            std::optional<BotRegion> region) override {
    return vision_.find(screen, name, threshold, region);
  }
  std::optional<Match> find_any(const cv::Mat& screen, const std::vector<std::string>& names,
                                std::optional<BotRegion> region) override {
    return vision_.find_any(screen, names, std::nullopt, region);
  }
  void begin_frame(const cv::Mat& screen) override { vision_.set_frame(screen); }
  std::vector<Match> find_all(const cv::Mat& screen, const std::string& name,
                              std::optional<double> threshold, std::optional<BotRegion> region,
                              int limit, double overlap) override {
    return vision_.find_all(screen, name, threshold, region, limit, overlap);
  }
  std::optional<std::pair<int, int>> click_offset(const std::string& name) override {
    return vision_.click_offset(name);
  }
  std::optional<std::filesystem::path> resolve(const std::string& name) override {
    return vision_.resolve(name);
  }
  std::pair<std::optional<Match>, cv::Mat> wait_for(const std::function<cv::Mat()>& grab,
                                                    const std::string& name, double timeout,
                                                    double interval,
                                                    std::optional<double> threshold,
                                                    std::optional<BotRegion> region) override {
    return vision_.wait_for(grab, name, timeout, interval, threshold, region);
  }

 private:
  Vision& vision_;
};

class OcrAdapter final : public IBotOcr {
 public:
  explicit OcrAdapter(OcrEngine& engine) : engine_(engine) {}
  std::vector<OcrLine> recognize(const cv::Mat& image, double timeout_sec) override {
    return engine_.recognize(image, timeout_sec);
  }
  std::string last_error() const override { return engine_.last_error(); }

 private:
  OcrEngine& engine_;
};

}  // namespace

// ------------------------------------------------------------------ constructors

RagnarokBot::RagnarokBot(IBotDevice& device_ref, IBotVision& vision_ref, IBotOcr& ocr_ref,
                         const Config& cfg_ref, Logger& log_ref, std::uint32_t rng_seed)
    : cfg(cfg_ref), log(log_ref) {
  device = &device_ref;
  vision = &vision_ref;
  ocr = &ocr_ref;
  init_after_deps(rng_seed);
}

RagnarokBot::RagnarokBot(MumuDevice& device_ref, Vision& vision_ref, const Config& cfg_ref,
                         Logger& log_ref, std::uint32_t rng_seed)
    : cfg(cfg_ref), log(log_ref) {
  owned_device_ = std::make_unique<MumuDeviceAdapter>(device_ref);
  owned_vision_ = std::make_unique<VisionAdapter>(vision_ref);
  owned_ocr_engine_ = std::make_unique<OcrEngine>(cfg_ref.ocr_backend);
  owned_ocr_adapter_ = std::make_unique<OcrAdapter>(*owned_ocr_engine_);
  device = owned_device_.get();
  vision = owned_vision_.get();
  ocr = owned_ocr_adapter_.get();
  // Phase 6: legacy match_threads=1 keeps the serial/no-cache path; otherwise
  // start background template preload for the engine session.
  vision_ref.set_match_threads(cfg_ref.match_threads);
  if (cfg_ref.match_threads != 1) {
    vision_ref.preload_async(vision_ref.template_names());
  }
  init_after_deps(rng_seed);
}

RagnarokBot::~RagnarokBot() = default;

void RagnarokBot::init_after_deps(std::uint32_t rng_seed) {
  popup_templates = POPUP_TEMPLATES;
  if (rng_seed == 0) {
    std::random_device rd;
    rng_seed_ = (static_cast<std::uint32_t>(rd()) << 1) ^ static_cast<std::uint32_t>(rd());
    if (rng_seed_ == 0) rng_seed_ = 1;
  } else {
    rng_seed_ = rng_seed;
  }
  rng_.seed(rng_seed_);

  const Json st = _load_state();
  _class2_done_pending = json_truthy(st["class2_pending"]);
  _switch_phase.reset();
  if (st["switch_phase"].is_string()) {
    const std::string phase = st["switch_phase"].get<std::string>();
    if (phase == "goto_login" || phase == "after_login") _switch_phase = phase;
  }
  _login_target.reset();
  if (_switch_phase) {
    try {
      const auto accounts = load_accounts();
      const Json& idx_v = st["target_index"];
      if (!idx_v.is_null()) {
        const int idx = json_to_int(idx_v);
        if (idx >= 0 && idx < static_cast<int>(accounts.size())) {
          _login_target = accounts[static_cast<size_t>(idx)];
        }
      }
    } catch (const std::exception&) {
      // Python: except (FileNotFoundError, ValueError): pass
    }
  }
  _stuck_since = now_sec();
}

// ------------------------------------------------------------------ persistent state

Json RagnarokBot::_load_state() { return load_state(); }

Json RagnarokBot::_save_state(const Json& changes) { return update_state(changes); }

// ------------------------------------------------------------------ restart / stuck

void RagnarokBot::_restart_game() {
  // บังคับปิดเกมแล้วเปิดใหม่เพื่อกลับไปหน้า title (ใช้ตอนสลับบัญชี)
  log_info("รีสตาร์ทเกมเพื่อกลับหน้า title ...");
  try {
    device->shell("am force-stop " + cfg.package, 15.0);
  } catch (const std::exception& e) {
    log_warning(fmt("force-stop ไม่สำเร็จ: %s", e.what()));
  }
  sleep_plain(1.5);
  try {
    device->start_app();
    invalidate_foreground_cache();
  } catch (const std::exception& e) {
    log_warning(fmt("เปิดเกมใหม่ไม่สำเร็จ: %s", e.what()));
  }
  sleep_plain(2.0);
}

bool RagnarokBot::_check_stuck(const cv::Mat& screen) {
  // ถ้าหน้าจอเหมือนเดิมไม่เปลี่ยนเลยติดกันนานเกิน stuck_timeout วินาที -> รีสตาร์ทเกม (คืน True ถ้ารีสตาร์ท)
  const double timeout = cfg.stuck_timeout;
  if (timeout <= 0) return false;
  // กำลังต่อสู้แบบ auto อยู่ (ปุ่มขวาเป็น "ยกเลิก" และไม่มีปุ่ม "การต่อสู้" ในสนาม) -> หน้าจออาจนิ่งได้นาน ห้ามรีสตาร์ท
  if (vision->exists(AUTO_BATTLE_ON_LABEL) &&
      vision->find(screen, AUTO_BATTLE_ON_LABEL).has_value() &&
      vision->exists(BRAVE_FIGHT_LABEL) && !vision->find(screen, BRAVE_FIGHT_LABEL).has_value()) {
    _stuck_since = now_sec();
    _stuck_fp.reset();
    return false;
  }
  const cv::Mat fp = _fingerprint(screen);
  const double now = now_sec();
  bool same = false;
  if (_stuck_fp.has_value() && !_stuck_fp->empty() && _stuck_fp->size() == fp.size()) {
    cv::Mat diff;
    cv::absdiff(fp, *_stuck_fp, diff);
    const double mean_diff = cv::mean(diff)[0];
    same = mean_diff < 1.5;
  }
  if (same) {
    if (now - _stuck_since >= timeout) {
      log_warning(fmt("หน้าจอค้างไม่เปลี่ยนนาน %.0f วิ (timeout %.0f วิ) -> ปิด/เปิดเกมใหม่ (ครั้งที่ %d)",
                      now - _stuck_since, timeout, _stuck_restarts + 1));
      _stuck_restarts += 1;
      _stuck_since = now;
      _stuck_fp.reset();
      _restart_game();
      return true;
    }
  } else {
    _stuck_since = now;
  }
  _stuck_fp = fp;
  return false;
}

// ------------------------------------------------------------------ tasks

void RagnarokBot::task_quest(std::optional<int> max_cycles) {
  // เดินเควสออโต้ (ดู docstring เต็มใน bot/automation.py)
  int cycle = 0;
  const int qx = cfg.quest_click_point[0];
  const int qy = cfg.quest_click_point[1];

  // รันครั้งแรกกับ login list: ถ้ายังไม่เคยเริ่มด้วยรายการบัญชี (current_index < 0) ให้เริ่มที่บัญชีแรก (id 1) ทันที
  if (!_switch_phase.has_value() && !_first_run_checked) {
    _first_run_checked = true;
    const Json st = _load_state();
    if (json_to_int(st["current_index"]) < 0) {
      log_info("รันครั้งแรกกับ login list: เริ่มที่บัญชี #1 (id แรกใน accounts.txt)");
      start_account_switch(0, "first_run");
    }
  }

  while (running.load()) {
    if (!ensure_game_foreground()) continue;
    cv::Mat screen = grab();

    // ระหว่างเปิดเกมใหม่/หมุนจอ MuMu อาจแคปได้เป็นแนวตั้ง (900x1600) ชั่วคราว
    // พิกัด/template ทั้งหมดเป็นแนวนอน -> รอจนจอกลับเป็นแนวนอนก่อน
    if (!_is_landscape(screen)) {
      if (!_portrait_warned) {
        log_info(fmt("จอเป็นแนวตั้ง %dx%d (เกมกำลังโหลด/หมุนจอ) -> รอจนเป็นแนวนอนก่อน", screen.cols,
                     screen.rows));
        _portrait_warned = true;
      }
      sleep_plain(0.5);
      continue;
    }
    _portrait_warned = false;

    cycle += 1;
    if (max_cycles && *max_cycles != 0 && cycle > *max_cycles) break;

    // -1) กันค้าง: ถ้าหน้าจอเดิมไม่เปลี่ยนเลยนานเกิน stuck_timeout -> รีสตาร์ทเกมแล้วเริ่มรอบใหม่
    if (_check_stuck(screen)) continue;

    // -0.5) ถ้าอยู่ใน Trial Dungeon แล้ว -> บันทึกว่าบัญชีนี้ "เข้าไปแล้ว" (จะได้ไม่เข้าซ้ำหลังจบด่าน)
    if ((!_trial_marked_for.has_value() || *_trial_marked_for != _current_account_id()) &&
        in_trial_dungeon(screen)) {
      _mark_trial_entered();
    }

    // 0) เพิ่งยืนยันเปลี่ยน Class 2 (Bard) ขั้นสุดท้าย -> ถ้ากลับเข้าหน้าเกมปกติแล้ว (เห็นแผงเควส) ถือว่าเสร็จ -> สลับบัญชีถัดไป
    if (_class2_done_pending && has_quest_tracker(screen)) {
      _on_class2_done();
      continue;
    }

    // 0.4) ตัวละครตาย -> กด "กลับไปยังจุดบันทึก" เพื่อฟื้นคืนชีพที่จุดเซฟ (มาก่อนสลับบัญชี/หน้าจออื่น)
    if (handle_death_screen(screen)) continue;

    // 0.45) ปุ่ม "ขัดจังหวะ" กลางจอ (ต้องกดให้ทันจังหวะ) -> กดทันที ก่อน handler อื่นที่ใช้เวลานาน
    if (handle_interrupt_prompt(screen)) continue;

    // 0.5) กำลังจะสลับบัญชี (goto_login) แต่ยังอยู่ในเกม -> ออกจากระบบผ่านเมนู ≡ -> ตั้งค่า -> กลับสู่หน้าล็อกอิน
    if (_switch_phase.has_value() && *_switch_phase == "goto_login" &&
        handle_return_to_login(screen)) {
      continue;
    }

    // 1) หน้าจอเลือกอาชีพ/กล่องยืนยันเปลี่ยนคลาส -> จัดการก่อน (ต้องมาก่อน popup_close)
    if (handle_class_choice(screen)) continue;

    // 1.2) กล่องยืนยันของบอร์ดเควส (ต้องเช็คก่อน popup_close)
    if (handle_board_confirm(screen)) continue;

    // 1.25) เห็นเควส [ไกด์] บนแผงเควสหน้าเกม -> เปิดหน้าเควสเพื่อไปปิดการติดตาม (ไม่เลื่อนหา)
    if (handle_quest_guide_hud(screen)) continue;

    // 1.3) หน้าเควส: ปิดการติดตามเควส "แนวทางการเล่น" (แท็บการเดินทาง) + เควส [ไกด์] (แท็บไกด์) ที่มองเห็น
    if (handle_quest_guide_tracking(screen)) continue;

    // 1.5) สิ่งที่ต้องคลิกก่อนเสมอ (แตะเพื่อข้าม / รูปมือแนะนำ / ป็อปอัป)
    if (handle_popups(screen)) continue;

    // 1.52) เกมจิ๊กซอว์
    if (handle_jigsaw(screen)) continue;

    // 1.55) เควส 'ลองขัดขืนดู': เปิดกระเป๋า -> สวมธนู -> ปิดกระเป๋า -> กดใช้สกิลเอง
    if (handle_resist_soldier(screen)) continue;

    // 1.6) หน้าช่องเก็บของ (เป๋า) ที่ไม่มีมือแนะนำแล้ว -> ปิดกลับเข้าเกม
    if (handle_inventory_close(screen)) continue;

    // 1.65) ตรวจว่าตัวละครเป็น Bard อยู่แล้วหรือไม่ -> ถ้าใช่ให้เปลี่ยน id ถัดไปทันที
    if (handle_class_check(screen)) continue;

    // 2) คำถามตัวเลือก (ข้อสอบเปลี่ยนอาชีพ) -> ตอบข้อที่ถูก
    if (handle_quiz(screen)) continue;

    // 2.5) เมนูสกิล (เควสอัปเกรดสกิล) -> กด + แล้ว ✓ จนหมดแต้ม
    if (handle_skill_menu(screen)) continue;

    // 2.6) หน้าจออัปแต้ม Stats
    if (handle_stats_screen(screen)) continue;

    // 2.7) ป็อปอัปเลือกเอฟเฟกต์อาชีพ
    if (handle_effect_select(screen)) continue;

    // 2.706) หน้า Forge
    if (handle_forge(screen)) continue;

    // 2.708) หน้า Wish
    if (handle_wish(screen)) continue;

    // 2.709) เมนู Pet
    if (handle_pet_menu(screen)) continue;

    // 2.71) โหมดกล้องถ่ายรูป
    if (handle_photo_mode(screen)) continue;

    // 2.72) บอร์ดเควส
    if (handle_board_quest(screen)) continue;

    // 2.73) งานมอบหมายค้างอยู่: เลื่อนหา '[งานมอบหมาย]' ที่แผง/list ด้านซ้ายแล้วกดเลือก
    if (handle_board_assignment_search(screen)) continue;

    // 2.74) ปุ่ม "Dungeon ทดสอบ" (Build Master) -> เข้า Trial Dungeon ได้ครั้งเดียวต่อบัญชี
    if (handle_dungeon_entry(screen)) continue;

    // 2.75) Brave Trials (ลุยด่านทดสอบ Pet)
    if (handle_brave_trial(screen)) continue;

    // 2.8) เปิด auto battle + ตั้งเป้าหมายมอนสเตอร์ทั้งหมด
    if (handle_auto_battle(screen)) continue;

    // 2.85) Dungeon ทดสอบสาย (Build Master) -> กดปุ่มโจมตีมุมขวาล่าง
    if (handle_dungeon_test(screen)) continue;

    // 3.1) หน้า title / แผงบัญชี / ล็อกอิน / เลือกตัวละคร (เปิดเกมใหม่หรือกำลังสลับ id)
    if (handle_login_flow(screen)) continue;

    // 3.4) บทสนทนาแบบมีตัวเลือก -> เลือกคำตอบ
    if (handle_dialogue_choice(screen)) continue;

    // 3.5) บทสนทนา/คัตซีน -> ข้าม
    if (handle_dialogue(screen)) continue;

    // 4) ปุ่มโต้ตอบลอย (เปิดหีบ/เก็บของ/พูดคุย)
    if (handle_interact(screen)) continue;

    // 4.5) toast "ไม่สามารถดำเนินการในสถานะปัจจุบันได้" (ติดสถานะพาหนะ/เลื่อน) -> ลงจากพาหนะก่อน
    if (handle_vehicle_state(screen)) continue;

    // 4.8) หน้าที่ไม่รู้จักแต่มีปุ่มย้อนกลับมุมซ้ายบน (เช่น Insert Card) -> กดออกไปเลย
    if (handle_generic_back(screen)) continue;

    // 5) คลิกแผงเควสซ้ายบน -> auto เดินไปตามเป้าหมาย
    if (!_can_act_on_game()) continue;
    log_info(fmt("คลิกแผงเควสซ้ายบน (%d, %d) เพื่อ auto เดินเควส", qx, qy));
    const int tap_x = qx + rand_int(-6, 6);
    const int tap_y = qy + rand_int(-4, 4);
    device->tap(tap_x, tap_y);

    // 5) รอระหว่างรอบ (นับเวลาจริงด้วย deadline) + คอยเช็คเฉพาะ handler ที่จำเป็นระหว่างรอ
    const double check_iv = std::max(0.05, cfg.check_interval);
    const double deadline = now_sec() + std::max(0.0, cfg.quest_click_interval);
    while (now_sec() < deadline && running.load()) {
      sleep_plain(check_iv);
      if (!game_in_foreground()) break;
      cv::Mat burst = grab();
      if (!_is_landscape(burst)) continue;
      if (handle_interrupt_prompt(burst) || handle_death_screen(burst) ||
          handle_popups(burst, {}, true) || handle_quest_guide_hud(burst) ||
          handle_quest_guide_tracking(burst) || handle_jigsaw(burst) ||
          handle_effect_select(burst) || handle_photo_mode(burst) ||
          handle_dialogue_choice(burst) || handle_dialogue(burst) || handle_interact(burst)) {
        break;
      }
    }
  }

  const bool exceeded = max_cycles && *max_cycles != 0 && cycle > *max_cycles;
  log_info(fmt("จบ task_quest (วนไป %d รอบ)", cycle - (exceeded ? 1 : 0)));
}

void RagnarokBot::task_farm(std::optional<int> max_cycles) {
  // ตัวอย่าง loop ฟาร์ม — แก้ชื่อ template/ขั้นตอนให้ตรงกับเกมจริง
  int cycle = 0;
  while (running.load()) {
    if (!ensure_game_foreground()) continue;
    cv::Mat screen = grab();
    if (!_is_landscape(screen)) {
      sleep_plain(0.5);
      continue;
    }
    cycle += 1;
    if (max_cycles && *max_cycles != 0 && cycle > *max_cycles) break;

    // 1) ปิดป็อปอัป/ของรางวัลก่อน
    if (handle_popups(screen)) continue;

    // 1.5) ตัวละครตาย -> กลับไปยังจุดบันทึก
    if (handle_death_screen(screen)) continue;

    // 2) เปิด Auto Battle ถ้ายังไม่เปิด
    auto m = find_any(screen, {"auto_battle_off"});
    if (m) {
      tap(*m);
      sleep_human(1.0, 2.0);
      continue;
    }

    // 3) กดสกิล/เก็บของเมื่อเจอปุ่มที่พร้อมกด
    m = find_any(screen, {"skill_ready", "loot_pickup"});
    if (m) {
      tap(*m);
      continue;
    }

    // 4) ไม่มีอะไรต้องทำ -> รอรอบถัดไป
    sleep_plain(1.0);
  }

  const bool exceeded = max_cycles && *max_cycles != 0 && cycle > *max_cycles;
  log_info(fmt("จบ task_farm (วนไป %d รอบ)", cycle - (exceeded ? 1 : 0)));
}

void RagnarokBot::run_loop(const std::string& task, std::optional<int> max_cycles) {
  if (task != "quest" && task != "farm") {
    throw std::invalid_argument("ไม่มี task '" + task + "' — มีให้เลือก: quest, farm");
  }
  if (_stop_requested.load()) {
    log_info("ได้รับคำสั่งหยุดก่อนเริ่ม — ไม่เริ่มทำงาน");
    return;
  }
  running.store(true);
  log_info(fmt("เริ่ม task '%s' (กด Ctrl+C หรือปุ่มหยุดใน GUI เพื่อหยุด)", task.c_str()));
  int consecutive_failures = 0;
  double last_fail_at = 0.0;
  struct RunningReset {
    std::atomic<bool>& running_ref;
    ~RunningReset() { running_ref.store(false); }
  } reset_guard{running};

  try {
    while (running.load()) {
      try {
        if (task == "quest") {
          task_quest(max_cycles);
        } else {
          task_farm(max_cycles);
        }
        break;
      } catch (const DeviceError& e) {
        // ADB/MuMu หลุดชั่วคราว (เช่น input service ยังไม่พร้อม) -> ต่อใหม่แล้วเล่นต่อ ไม่ให้บอทตาย
        const double now = now_sec();
        if (now - last_fail_at > 60.0) consecutive_failures = 0;
        last_fail_at = now;
        consecutive_failures += 1;
        log_warning(fmt("ADB/MuMu มีปัญหา: %s -> กำลังเชื่อมต่อใหม่ (ครั้งที่ %d)", e.what(),
                        consecutive_failures));
        sleep_plain(1.0);
        if (device->reconnect(10.0)) {
          if (consecutive_failures >= 5) {
            throw DeviceError(fmt("ADB/MuMu ยังใช้ไม่ได้หลังลองซ้ำ %d ครั้ง: %s",
                                  consecutive_failures, e.what()));
          }
          invalidate_foreground_cache();
          log_info("เชื่อมต่อ ADB กลับมาแล้ว -> เล่นต่อ");
          continue;
        }
        log_warning(fmt("เชื่อมต่อ ADB ไม่ได้ -> ลองเปิด/รอ MuMu instance %d", cfg.instance));
        try {
          device->launch(true, 120.0);
          invalidate_foreground_cache();
          const auto serial = device->serial();
          log_info(fmt("MuMu พร้อมแล้ว (ADB %s) -> เล่นต่อ",
                       serial ? serial->c_str() : "None"));
          continue;
        } catch (const DeviceError& e2) {
          log_error(fmt("เปิด/เชื่อมต่อ MuMu ไม่สำเร็จ: %s", e2.what()));
          if (consecutive_failures >= 5) {
            throw DeviceError(fmt("เชื่อมต่อ MuMu/ADB ไม่ได้: %s", e2.what()));
          }
          sleep_plain(5.0);
        }
      }
    }
  } catch (const DeviceError&) {
    throw;
  }
}

}  // namespace hail_hydra
