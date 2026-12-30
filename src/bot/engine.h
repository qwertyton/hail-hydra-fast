#pragma once

// Port of bot/automation.py class RagnarokBot.
// Behaviour, handler order, state fields, Thai log messages and constants are
// kept faithfully aligned with the Python reference (SPEC.md 1.4 / 3.4).

#include "bot/constants.h"
#include "bot/interfaces.h"
#include "core/accounts.h"
#include "core/config.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "vision/match.h"

#include <opencv2/core/mat.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hail_hydra {

class MumuDevice;
class Vision;
class OcrEngine;

namespace bot_detail {

// Python %-style message formatting (same Thai strings / argument order).
template <typename... Args>
std::string fmt(const char* format, Args... args) {
  const int n = std::snprintf(nullptr, 0, format, args...);
  if (n <= 0) return {};
  std::string out(static_cast<size_t>(n) + 1, '\0');
  std::snprintf(out.data(), out.size(), format, args...);
  out.resize(static_cast<size_t>(n));
  return out;
}

}  // namespace bot_detail

class RagnarokBot {
 public:
  static constexpr const char* kLogName = "bot.automation";

  // Interface constructor (used by tests/replay with fakes).
  RagnarokBot(IBotDevice& device, IBotVision& vision, IBotOcr& ocr, const Config& cfg, Logger& log,
              std::uint32_t rng_seed = 0);
  // Convenience constructor wrapping the real MumuDevice / Vision / OcrEngine.
  RagnarokBot(MumuDevice& device, Vision& vision, const Config& cfg, Logger& log,
              std::uint32_t rng_seed = 0);
  ~RagnarokBot();
  RagnarokBot(const RagnarokBot&) = delete;
  RagnarokBot& operator=(const RagnarokBot&) = delete;

  // ---- dependencies / configuration (Python self.device / self.vision / self.cfg / self.log) ----
  IBotDevice* device = nullptr;
  IBotVision* vision = nullptr;
  IBotOcr* ocr = nullptr;
  Config cfg;
  Logger& log;

  // ---- Python-compatible internal state (same names as bot/automation.py __init__) ----
  std::vector<std::string> popup_templates;
  std::atomic<bool> running{false};
  std::atomic<bool> _stop_requested{false};
  int _dialogue_skips = 0;
  int _stats_clicks = 0;
  int _no_quest_frames = 0;
  int _brave_start_tries = 0;
  double _brave_cooldown_until = 0.0;
  bool _brave_proceed_pressed = false;  // เคยกด "ดำเนินการ" ใน Brave Trials (ใช้กัน auto ตอนปุ่มยังเป็นสถานะเริ่ม)
  double _brave_proceed_guard_until = 0.0;  // กันกดปุ่มซ้ายซ้ำทันทีหลังกด "ดำเนินการ"
  bool _brave_cancel_state_seen = false;  // เคยเห็นปุ่มซ้าย "ยกเลิก" แล้ว (ไว้จับตอนปุ่ม reset เมื่อเปลี่ยนด่าน)
  std::optional<std::string> _popup_repeat_name;
  std::optional<std::pair<int, int>> _popup_repeat_pos;
  int _popup_repeat_count = 0;
  bool _popup_repeat_warned = false;
  double _auto_tap_ready_at = 0.0;
  int _board_activity_tries = 0;
  double _board_activity_clicked_at = 0.0;
  double _board_activity_ignore_until = 0.0;
  double _board_assignment_search_until = 0.0;
  int _board_assignment_scroll_step = 0;
  bool _char_create_named = false;
  // ---- state ที่บันทึกลง state.json (จำข้ามการรัน) ----
  bool _class2_done_pending = false;
  std::optional<std::string> _switch_phase;
  std::optional<Account> _login_target;
  double _login_submit_guard_until = 0.0;
  int _login_submit_attempts = 0;
  int _title_wait = 0;
  double _restart_guard_until = 0.0;
  double _server_select_guard_until = 0.0;
  double _return_login_menu_guard_until = 0.0;
  bool _item_qty_maxed = false;        // ป็อปอัป "เลือกจำนวน": กด MAX แล้วหรือยัง (ขั้นถัดไปคือยืนยัน)
  double _item_qty_guard_until = 0.0;  // กันกดยืนยันซ้ำระหว่างป็อปอัปกำลังปิด
  std::optional<std::string> _class_check_stage;  // None | "opening"
  int _class_check_waits = 0;
  int _class_check_misses = 0;       // จำนวนครั้งที่ยังไม่เจอป้าย Bard (กันภาพช่วงเปลี่ยนหน้าจอ)
  int _class_check_retries = 0;      // จำนวนครั้งที่เปิดหน้าข้อมูลตัวละครไม่สำเร็จ (จะลองใหม่เรื่อย ๆ)
  double _class_check_retry_at = 0.0;
  std::optional<std::string> _class_check_done_for;  // id ของบัญชีที่ตรวจอาชีพแล้ว (กันเปิดซ้ำ)
  bool _photo_taken = false;
  bool _resist_active = false;
  bool _resist_bow_ready = false;
  int _resist_miss = 0;
  int _resist_taps = 0;
  double _resist_bow_tap_at = 0.0;
  double _resist_replace_tap_at = 0.0;
  bool _first_run_checked = false;
  std::optional<cv::Mat> _stuck_fp;
  double _stuck_since = 0.0;
  int _stuck_restarts = 0;
  bool _portrait_warned = false;
  std::optional<std::string> _trial_marked_for;
  int _jigsaw_step = 0;
  bool _quest_travel_checked = false;
  bool _quest_guide_checked = false;
  bool _quest_pending_detail = false;
  int _quest_eye_clicks = 0;
  int _quest_detail_misses = 0;
  double _quest_guard_until = 0.0;
  int _quest_tab_switch_attempts = 0;
  double _quest_hud_guard_until = 0.0;
  int _quest_guide_scrolls = 0;
  bool _quest_scroll_pending = false;
  std::optional<cv::Mat> _quest_scroll_fp;
  bool _quest_assigned_checked = false;
  std::unordered_map<std::string, std::optional<cv::Mat>> _purple_tpl_cache;
  std::unordered_map<std::string, std::optional<cv::Mat>> _green_tpl_cache;
  bool _forge_done = false;
  int _wish_step = 0;
  bool _wish_x10_used = false;
  bool _pet_upgraded = false;
  std::optional<std::string> _fg_warn_key;
  double _fg_launch_after = 0.0;
  // Phase 6 optional foreground cache (TTL cfg.foreground_cache_ms, 0 = off).
  std::optional<std::string> _fg_cache_value;
  double _fg_cache_until = 0.0;

  // Test hooks: replace sleeping without changing handler logic.
  std::function<void()> sleep_human_override;
  std::function<void(double)> sleep_plain_override;

  // ---- persistent state ----
  // Empty paths keep Quest defaults (root state.json / accounts.*). Harvest
  // worker points these at modes/harvest so login state/accounts stay isolated.
  void set_storage_paths(std::filesystem::path state_file, std::filesystem::path accounts_dir);
  Json _load_state();
  Json _save_state(const Json& changes);
  std::vector<Account> _load_accounts();
  // Marks the active account in done_ids (uses the active storage paths).
  void mark_current_account_done(const std::string& last_screen = {});

  // ---- Harvest login (reuses the Quest title/login/char-select handlers) ----
  bool is_login_screen(const cv::Mat& screen);
  // Returns true immediately when the current screen is not a login screen;
  // otherwise logs in with the active storage's accounts/state until char
  // select completes. On failure returns false and fills `error` if provided.
  bool task_login(std::function<bool()> stop_check = {}, std::string* error = nullptr);

  // ---- helpers ----
  cv::Mat grab();
  std::string foreground_package();
  bool game_in_foreground();
  // Clears the cached foreground package; called after start_app/reconnect/
  // launch/state changes that can change the foreground app.
  void invalidate_foreground_cache();
  void _handle_not_game_foreground(const std::string& pkg);
  bool ensure_game_foreground();
  bool _can_act_on_game();
  bool _clear_text();
  bool _input_text(const std::string& text);
  void sleep_plain(double seconds);
  void sleep_human(std::optional<double> lo = std::nullopt,
                   std::optional<double> hi = std::nullopt);
  void request_stop();
  void tap(const Match& match);
  void tap_at(int x, int y, const std::string& label = "");
  std::optional<Match> click(const std::string& name,
                             std::optional<cv::Mat> screen = std::nullopt, double timeout = 0.0,
                             std::optional<double> threshold = std::nullopt,
                             std::optional<BotRegion> region = std::nullopt);
  std::optional<Match> find_any(const cv::Mat& screen, const std::vector<std::string>& names,
                                std::optional<BotRegion> region = std::nullopt);
  std::optional<Match> _find(const cv::Mat& screen, const std::string& name);
  bool has_quest_tracker(const cv::Mat& screen);
  bool in_trial_dungeon(const cv::Mat& screen);
  static bool _is_landscape(const cv::Mat& screen);
  static cv::Mat _fingerprint(const cv::Mat& screen);
  int rand_int(int a, int b);
  double rand_uniform(double a, double b);

  // ---- popups ----
  std::optional<Match> handle_item_quantity(const cv::Mat& screen);
  void _reset_popup_repeat();
  bool _same_popup_spot(const std::string& name, const Match& m);
  std::optional<Match> handle_popups(std::optional<cv::Mat> screen = std::nullopt,
                                     std::vector<std::string> extra = {}, bool quick = false);
  bool handle_auto_battle(const cv::Mat& screen);

  // ---- dialogue / interact ----
  bool handle_dialogue(const cv::Mat& screen);
  bool handle_quiz(const cv::Mat& screen);
  bool handle_dialogue_choice(const cv::Mat& screen);
  bool handle_interact(const cv::Mat& screen);
  bool handle_interrupt_prompt(const cv::Mat& screen);
  bool handle_vehicle_state(const cv::Mat& screen);
  bool handle_generic_back(const cv::Mat& screen);

  // ---- skill / effect / stats / jigsaw (misc) ----
  std::optional<std::pair<int, int>> _find_skill_confirm_color(const cv::Mat& screen);
  bool handle_skill_menu(const cv::Mat& screen);
  static bool _effect_confirm_is_enabled(const cv::Mat& screen, int cx, int cy);
  bool handle_effect_select(const cv::Mat& screen);
  bool handle_stats_screen(const cv::Mat& screen);
  bool handle_jigsaw(const cv::Mat& screen);

  // ---- quest guide ----
  bool _find_purple_hud_label(const cv::Mat& screen, const std::string& name,
                              double threshold = 0.85);
  bool handle_quest_guide_hud(const cv::Mat& screen);
  std::optional<Match> _quest_detail_eye(const cv::Mat& screen);
  static std::optional<cv::Mat> _quest_list_fp(const cv::Mat& screen);
  void _scroll_guide_list_to_top();
  std::optional<Match> _find_green_label(const cv::Mat& screen, const std::string& name,
                                         const std::array<int, 4>& region,
                                         double threshold = 0.9);
  bool handle_quest_guide_tracking(const cv::Mat& screen);

  // ---- board / brave / dungeon ----
  bool handle_board_confirm(const cv::Mat& screen);
  bool handle_board_quest(const cv::Mat& screen);
  bool handle_board_assignment_search(const cv::Mat& screen);
  bool handle_death_screen(const cv::Mat& screen);
  bool handle_brave_trial(const cv::Mat& screen);
  bool handle_dungeon_entry(const cv::Mat& screen);
  bool handle_dungeon_test(const cv::Mat& screen);

  // ---- forge / wish / pet / photo ----
  bool handle_forge(const cv::Mat& screen);
  bool handle_wish(const cv::Mat& screen);
  bool handle_pet_menu(const cv::Mat& screen);
  bool handle_photo_mode(const cv::Mat& screen);

  // ---- resist soldier / inventory ----
  bool handle_resist_soldier(const cv::Mat& screen);
  bool handle_inventory_close(const cv::Mat& screen);

  // ---- class / login / account switch / OCR ----
  bool handle_class_choice(const cv::Mat& screen);
  bool handle_class_check(const cv::Mat& screen);
  std::string _current_account_id();
  void _mark_trial_entered();
  void _mark_class2_done_and_switch(const std::string& reason, const std::string& message);
  void _on_class2_done();
  bool start_account_switch(std::optional<int> target_index = std::nullopt,
                            const std::string& reason = "class2_done");
  bool handle_login_flow(const cv::Mat& screen);
  void _do_login_inputs(const cv::Mat& screen = cv::Mat());
  void _finish_account_switch();
  void _restart_game();
  std::string _target_server_name();
  bool _title_server_is_target(const cv::Mat& screen);
  bool _ocr_line_matches(const OcrLine& line, const std::string& target,
                         double min_ratio = 0.82);
  std::optional<OcrLine> _ocr_find_line(const std::vector<OcrLine>& lines,
                                        const std::string& target, int x_min = 0,
                                        int x_max = 99999);
  void _select_target_server();
  bool handle_return_to_login(const cv::Mat& screen);

  // ---- stuck check / tasks ----
  bool _check_stuck(const cv::Mat& screen);
  void task_quest(std::optional<int> max_cycles = std::nullopt);
  void run_loop(const std::string& task = "quest",
                std::optional<int> max_cycles = std::nullopt);

  void log_info(const std::string& message) { log.info(kLogName, message); }
  void log_warning(const std::string& message) { log.warning(kLogName, message); }
  void log_error(const std::string& message) { log.error(kLogName, message); }
  void log_debug(const std::string& message) { log.debug(kLogName, message); }

 private:
  void init_after_deps(std::uint32_t rng_seed);

  std::mt19937 rng_;
  std::uint32_t rng_seed_ = 0;

  std::filesystem::path state_file_path_;
  std::filesystem::path accounts_dir_path_;
  void load_persistent_fields();

  std::unique_ptr<IBotDevice> owned_device_;
  std::unique_ptr<IBotVision> owned_vision_;
  std::unique_ptr<OcrEngine> owned_ocr_engine_;
  std::unique_ptr<IBotOcr> owned_ocr_adapter_;
};

}  // namespace hail_hydra
