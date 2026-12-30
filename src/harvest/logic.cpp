#include "harvest/logic.h"

#include "core/time_util.h"
#include "core/utf8.h"
#include "device/device_error.h"
#include "harvest/items.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <random>
#include <set>

namespace hail_hydra {

Logger& harvest_logger() {
  static Logger logger;
  return logger;
}

namespace {

// Constants mirrored from bot/automation.py (only what the harvest loop needs).
const std::vector<std::string> kAlwaysClickTemplates = {
    "tap_to_skip",
    "tap_to_skip2",
    "loading_start_btn",
    "mount_confirm_btn",
    "proceed_btn",
    "proceed_btn_alt",
    "tutorial_hand_function",
    "tutorial_hand_brave_reward",
    "tutorial_hand_newquest",
    "tutorial_hand_forge_go",
    "tutorial_hand_skill_menu",
    "tutorial_hand_autopotion",
    "tutorial_hand",
    "tutorial_hand2",
    "tutorial_hand_menu",
    "tutorial_hand_equip",
    "tutorial_hand_gear",
    "tutorial_hand_card",
    "tutorial_hand_potion",
    "tutorial_hand_hp",
    "tutorial_hand_item",
    "tutorial_hand_sp",
    "tutorial_hand_item2",
    "tutorial_hand_quickslot",
    "tutorial_hand_build",
    "build_plan_play",
};

const std::vector<std::string> kPopupTemplates = {
    "item_use_btn",    "popup_confirm",   "popup_close",     "popup_event_close",
    "popup_x_red",     "promo_popup_close", "reward_ok",    "announcement_close",
};

const std::vector<std::string> kProceedBtnTemplates = {"proceed_btn", "proceed_btn_alt"};
const std::string kBraveCancelLabelTemplate = "brave_cancel_label";
const std::string kItemQuantityMaxTemplate = "item_quantity_max_btn";
const std::string kItemQuantityConfirmTemplate = "item_quantity_confirm_btn";
const std::string kDeathSavepointTemplate = "death_savepoint_btn";
const std::string kInterruptPromptTemplate = "interrupt_prompt";
const int kPopupRepeatLimit = 3;
const int kPopupRepeatRadius = 12;

std::string format_score(double score) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.2f", score);
  return buf;
}

std::string opt_py_str(const std::optional<std::string>& value) {
  return value ? *value : "None";
}

bool is_proceed(const std::string& name) {
  return std::find(kProceedBtnTemplates.begin(), kProceedBtnTemplates.end(), name) !=
         kProceedBtnTemplates.end();
}

std::mt19937& sleep_rng() {
  static thread_local std::mt19937 rng([] {
    std::random_device rd;
    return std::mt19937(rd());
  }());
  return rng;
}

bool plus_button_blue(const cv::Mat& screen, int cx, int cy) {
  if (screen.empty() || screen.type() != CV_8UC3) return false;
  static constexpr int kOffsets[][2] = {
      {-16, -12}, {-10, -14}, {10, -14}, {16, -12},
      {-16, 12},  {-10, 14},  {10, 14},  {16, 12},
  };
  int blue = 0;
  int total = 0;
  for (const auto& off : kOffsets) {
    const int x = cx + off[0];
    const int y = cy + off[1];
    if (x < 0 || y < 0 || x >= screen.cols || y >= screen.rows) continue;
    const cv::Vec3b c = screen.at<cv::Vec3b>(y, x);
    ++total;
    if (c[0] > c[2] + 40 && c[0] > c[1] + 20) ++blue;
  }
  return total > 0 && blue * 2 >= total;
}

std::vector<int> extract_integers(const std::string& text) {
  std::vector<int> out;
  long long value = 0;
  bool in_num = false;
  for (char ch : text) {
    if (ch >= '0' && ch <= '9') {
      if (!in_num) {
        in_num = true;
        value = 0;
      }
      if (value < 1000000000LL) value = value * 10 + (ch - '0');
    } else if (in_num) {
      out.push_back(static_cast<int>(value));
      in_num = false;
    }
  }
  if (in_num) out.push_back(static_cast<int>(value));
  return out;
}

std::optional<std::vector<OcrLine>> ocr_crop_scaled(HarvestOcr* ocr, const cv::Mat& screen,
                                                    double fx1, double fy1, double fx2,
                                                    double fy2, double scale) {
  if (ocr == nullptr || screen.empty()) return std::nullopt;
  const int x1 = std::max(0, static_cast<int>(screen.cols * fx1));
  const int y1 = std::max(0, static_cast<int>(screen.rows * fy1));
  const int x2 = std::min(screen.cols, static_cast<int>(screen.cols * fx2));
  const int y2 = std::min(screen.rows, static_cast<int>(screen.rows * fy2));
  if (x2 <= x1 || y2 <= y1) return std::nullopt;
  cv::Mat crop = screen(cv::Rect(x1, y1, x2 - x1, y2 - y1));
  cv::Mat big;
  cv::resize(crop, big, cv::Size(), scale, scale, cv::INTER_CUBIC);
  return ocr->recognize(big);
}

}  // namespace

HarvestBot::HarvestBot(HarvestDevice& device, HarvestVision& vision, Config cfg,
                       HarvestVision& harvest_vision, HarvestConfig harvest_cfg,
                       StatusCallback status_cb, HarvestOcr* ocr)
    : device_(device),
      vision_(vision),
      cfg_(std::move(cfg)),
      harvest_vision_(harvest_vision),
      hcfg_(std::move(harvest_cfg)),
      status_cb_(std::move(status_cb)),
      ocr_(ocr),
      popup_templates_(kPopupTemplates) {}

void HarvestBot::request_stop() {
  stop_requested_ = true;
  running_ = false;
}

// ---------- virtual seams (base implementations mirror RagnarokBot) ----------

cv::Mat HarvestBot::grab() { return device_.screenshot(); }

std::string HarvestBot::foreground_package() {
  try {
    return device_.foreground_package();
  } catch (const std::exception&) {
    // Python logs at debug level; the worker logger is INFO so it is dropped.
    return "";
  }
}

bool HarvestBot::game_in_foreground() { return foreground_package() == cfg_.package; }

void HarvestBot::_handle_not_game_foreground(const std::string& pkg) {
  const double now = now_sec();
  const std::string key = pkg.empty() ? "(ไม่ทราบ)" : pkg;
  if (!fg_warn_key_ || *fg_warn_key_ != key) {
    fg_warn_key_ = key;
    harvest_logger().warning(
        "bot.automation",
        "เกม " + cfg_.package + " ยังไม่ได้อยู่หน้าจอ (ตอนนี้: " + key +
            ") -> เปิดเกมแล้วรอจนขึ้นหน้าเกม (จะไม่คลิกหน้าจอ/แอปอื่น)");
  }
  if (now >= fg_launch_after_) {
    fg_launch_after_ = now + 3.0;
    try {
      device_.start_app();
      harvest_logger().info("bot.automation",
                            "สั่งเปิดเกม " + cfg_.package + " แล้ว รอจนเกมขึ้นหน้าจอ ...");
    } catch (const DeviceError& e) {
      harvest_logger().warning("bot.automation",
                               "สั่งเปิดเกมไม่สำเร็จ: " + std::string(e.what()) + " (จะลองใหม่)");
    }
  }
  sleep_seconds(0.5);
}

bool HarvestBot::ensure_game_foreground() {
  const std::string pkg = foreground_package();
  if (pkg == cfg_.package) {
    fg_warn_key_ = std::nullopt;
    fg_launch_after_ = 0.0;
    return true;
  }
  _handle_not_game_foreground(pkg);
  return false;
}

bool HarvestBot::_can_act_on_game() {
  const std::string pkg = foreground_package();
  if (pkg == cfg_.package) return true;
  _handle_not_game_foreground(pkg);
  return false;
}

void HarvestBot::sleep_human(std::optional<double> lo, std::optional<double> hi) {
  const double scale = std::max(0.05, cfg_.sleep_scale);
  const double lower = (lo ? *lo : cfg_.delay_min) * scale;
  const double upper = (hi ? *hi : cfg_.delay_max) * scale;
  if (upper <= 0.0 && lower <= 0.0) return;
  const double low = std::min(lower, upper);
  const double high = std::max(lower, upper);
  std::uniform_real_distribution<double> dist(low, high);
  const double total = std::max(0.0, dist(sleep_rng()));
  const double deadline = now_sec() + total;
  while (!stop_requested_) {
    const double remaining = deadline - now_sec();
    if (remaining <= 0.0) return;
    sleep_seconds(std::min(0.1, remaining));
  }
}

bool HarvestBot::_is_landscape(const cv::Mat& screen) {
  if (screen.empty()) return false;
  const int h = screen.rows;
  const int w = screen.cols;
  return w >= h;
}

void HarvestBot::tap(const Match& match) {
  if (!_can_act_on_game()) return;
  std::optional<std::pair<int, int>> offset;
  if (vision_.exists(match.name)) offset = vision_.click_offset(match.name);
  int x = 0;
  int y = 0;
  if (offset) {
    x = match.x + offset->first;
    y = match.y + offset->second;
  } else {
    const auto center = match.center();
    x = center.first;
    y = center.second;
  }
  harvest_logger().info("bot.automation", "แตะ " + match.name + " ที่ (" + std::to_string(x) +
                                              ", " + std::to_string(y) + ") คะแนน " +
                                              format_score(match.score));
  device_.tap(x, y);
  sleep_human();
}

std::optional<Match> HarvestBot::find_any(const cv::Mat& screen,
                                          const std::vector<std::string>& names) {
  for (const auto& name : names) {
    if (!vision_.exists(name)) continue;
    auto m = vision_.find(screen, name);
    if (m) return m;
  }
  return std::nullopt;
}

std::optional<Match> HarvestBot::_find(const cv::Mat& screen, const std::string& name) {
  if (!vision_.exists(name)) return std::nullopt;
  return vision_.find(screen, name);
}

void HarvestBot::_reset_popup_repeat() {
  popup_repeat_name_ = std::nullopt;
  popup_repeat_pos_ = std::nullopt;
  popup_repeat_count_ = 0;
  popup_repeat_warned_ = false;
}

bool HarvestBot::_same_popup_spot(const std::string& name, const Match& m) {
  if (!popup_repeat_name_ || *popup_repeat_name_ != name || !popup_repeat_pos_) return false;
  const int px = popup_repeat_pos_->first;
  const int py = popup_repeat_pos_->second;
  return std::abs(m.x - px) <= kPopupRepeatRadius && std::abs(m.y - py) <= kPopupRepeatRadius;
}

std::optional<Match> HarvestBot::handle_item_quantity(const cv::Mat& screen) {
  auto ok = _find(screen, kItemQuantityConfirmTemplate);
  if (!ok) {
    item_qty_maxed_ = false;
    return std::nullopt;
  }
  if (now_sec() < item_qty_guard_until_) return ok;
  if (!item_qty_maxed_) {
    auto mx = _find(screen, kItemQuantityMaxTemplate);
    if (mx) {
      harvest_logger().info("bot.automation", "ป็อปอัปเลือกจำนวนไอเทม -> กด MAX");
      tap(*mx);
      item_qty_maxed_ = true;
      sleep_human(0.5, 0.9);
      return mx;
    }
  }
  harvest_logger().info("bot.automation", "ป็อปอัปเลือกจำนวนไอเทม -> กดยืนยัน");
  tap(*ok);
  item_qty_maxed_ = false;
  item_qty_guard_until_ = now_sec() + 1.8;
  sleep_human(0.8, 1.4);
  return ok;
}

std::optional<Match> HarvestBot::handle_popups(const cv::Mat& screen,
                                               const std::vector<std::string>& extra,
                                               bool quick) {
  auto m_qty = handle_item_quantity(screen);
  if (m_qty) return m_qty;

  const double now = now_sec();
  const bool cancel_visible = _find(screen, kBraveCancelLabelTemplate).has_value();
  if (cancel_visible) {
    brave_proceed_pressed_ = true;
    brave_cancel_state_seen_ = true;
  } else {
    if (brave_cancel_state_seen_) {
      brave_proceed_pressed_ = false;
      brave_proceed_guard_until_ = 0.0;
      brave_cancel_state_seen_ = false;
      harvest_logger().info(
          "bot.automation",
          "ปุ่มซ้าย Brave Trials รีเซ็ตกลับสู่ปกติ (เช่น เปลี่ยนด่าน) -> ตรวจปุ่มใหม่ทันที");
    } else if (now >= brave_proceed_guard_until_) {
      brave_proceed_pressed_ = false;
    }
  }
  const bool blocked_proceed = cancel_visible || now < brave_proceed_guard_until_;

  std::vector<std::string> names;
  if (quick) {
    for (const char* n :
         {"tap_to_skip", "tap_to_skip2", "loading_start_btn", "mount_confirm_btn", "proceed_btn",
          "proceed_btn_alt", "tutorial_hand_function", "tutorial_hand_brave_reward",
          "tutorial_hand_newquest", "tutorial_hand_forge_go", "tutorial_hand_skill_menu"}) {
      names.emplace_back(n);
    }
    for (const auto& n : extra) names.push_back(n);
    for (const auto& n : popup_templates_) names.push_back(n);
  } else {
    names = kAlwaysClickTemplates;
    for (const auto& n : extra) names.push_back(n);
    for (const auto& n : popup_templates_) names.push_back(n);
  }
  if (blocked_proceed) {
    names.erase(std::remove_if(names.begin(), names.end(), [](const std::string& n) {
                  return is_proceed(n);
                }),
                names.end());
  }

  std::optional<Match> m;
  std::vector<std::string> remaining = names;
  while (!remaining.empty()) {
    auto cand = find_any(screen, remaining);
    if (!cand) break;
    if (_same_popup_spot(cand->name, *cand)) {
      ++popup_repeat_count_;
    } else {
      popup_repeat_name_ = cand->name;
      popup_repeat_pos_ = std::make_pair(cand->x, cand->y);
      popup_repeat_count_ = 1;
      popup_repeat_warned_ = false;
    }
    if (popup_repeat_count_ > kPopupRepeatLimit) {
      if (!popup_repeat_warned_) {
        popup_repeat_warned_ = true;
        harvest_logger().warning(
            "bot.automation",
            "template '" + cand->name + "' ตรงจุดเดิมซ้ำ " + std::to_string(kPopupRepeatLimit) +
                " ครั้งแต่หน้าจอไม่เปลี่ยน -> ข้าม (น่าจะจับภาพผิด)");
      }
      remaining.erase(std::remove(remaining.begin(), remaining.end(), cand->name),
                      remaining.end());
      continue;
    }
    m = cand;
    break;
  }

  if (!m) {
    if (popup_repeat_count_ > kPopupRepeatLimit && popup_repeat_name_) {
      const std::string name = *popup_repeat_name_;
      std::optional<Match> still;
      if (vision_.exists(name)) still = vision_.find(screen, name);
      if (!still || !_same_popup_spot(name, *still)) _reset_popup_repeat();
    } else {
      _reset_popup_repeat();
    }
    return std::nullopt;
  }

  if (m->name == "tutorial_hand_newquest") {
    auto pm = find_any(screen, popup_templates_);
    if (pm) m = pm;
  }
  tap(*m);
  if (is_proceed(m->name)) {
    brave_proceed_pressed_ = true;
    brave_proceed_guard_until_ = now_sec() + 1.8;
    harvest_logger().info(
        "bot.automation",
        "กด 'ดำเนินการ' แล้ว -> จะไม่กดซ้ำระหว่างที่ปุ่มยังเป็น 'ยกเลิก' (ถ้ากลับเป็น 'ดำเนินการ' จะกดใหม่ได้)");
  }
  sleep_human(0.5, 1.2);
  return m;
}

bool HarvestBot::handle_death_screen(const cv::Mat& screen) {
  auto m = _find(screen, kDeathSavepointTemplate);
  if (!m) return false;
  harvest_logger().info("bot.automation", "ตัวละครตาย -> กด 'กลับไปยังจุดบันทึก'");
  tap(*m);
  sleep_human(1.0, 1.6);
  return true;
}

bool HarvestBot::handle_interrupt_prompt(const cv::Mat& screen) {
  if (!vision_.exists(kInterruptPromptTemplate)) return false;
  auto m = vision_.find(screen, kInterruptPromptTemplate);
  if (!m) return false;
  harvest_logger().info("bot.automation", "เจอปุ่ม 'ขัดจังหวะ' กลางจอ -> กดทันที");
  tap(*m);
  sleep_human(0.15, 0.3);
  return true;
}

// ---------- harvest-specific helpers ----------

void HarvestBot::_emit(const std::string& state, const std::string& message, const Json& extra) {
  Json payload = Json::object();
  payload["state"] = state;
  payload["message"] = message;
  payload["cycles"] = cycles_;
  if (hcfg_.selected_item) {
    payload["selected_item"] = *hcfg_.selected_item;
  } else {
    payload["selected_item"] = nullptr;
  }
  if (extra.is_object()) {
    for (auto it = extra.begin(); it != extra.end(); ++it) {
      payload[it.key()] = it.value();
    }
  }
  try {
    if (status_cb_) status_cb_(payload);
  } catch (...) {
    // Python: except Exception: pass
  }
}

bool HarvestBot::_h_exists(const std::optional<std::string>& name) {
  if (!name || name->empty()) return false;
  try {
    return harvest_vision_.exists(*name);
  } catch (...) {
    return false;
  }
}

std::optional<Match> HarvestBot::_h_find(const cv::Mat& screen,
                                         const std::optional<std::string>& name) {
  if (!name || name->empty()) return std::nullopt;
  if (!_h_exists(name)) {
    if (std::find(missing_warned_.begin(), missing_warned_.end(), *name) == missing_warned_.end()) {
      missing_warned_.push_back(*name);
      harvest_logger().warning("bot.harvest",
                               "ไม่พบ template ของ harvest: " + *name + " (ข้ามขั้นตอนนี้)");
    }
    return std::nullopt;
  }
  return harvest_vision_.find(screen, *name);
}

std::optional<Match> HarvestBot::_h_find_item(const cv::Mat& screen, const std::string& name) {
  if (!_h_exists(name)) return _h_find(screen, name);
  // Item templates are captured from the large detail-preview icon (95x95),
  // while the selectable slots in the Life Jobs grid are rendered smaller.
  // Match scaled-down templates inside the grid area first so the bot taps
  // the slot of the configured item instead of the preview of whichever item
  // happens to be selected already.
  if (!screen.empty() && screen.cols >= 400 && screen.rows >= 300) {
    const int x1 = static_cast<int>(screen.cols * 0.12);
    const int y1 = static_cast<int>(screen.rows * 0.17);
    const int x2 = static_cast<int>(screen.cols * 0.42);
    const int y2 = static_cast<int>(screen.rows * 0.80);
    std::optional<Match> best;
    for (double scale : {0.86, 0.88, 0.90}) {
      auto m = harvest_vision_.find_scaled(screen, name, scale, 0.60, x1, y1, x2, y2);
      if (m && (!best || m->score > best->score)) best = m;
    }
    if (best) return best;
  }
  return _h_find(screen, name);
}

std::optional<Match> HarvestBot::_h_find_gather_prompt(const cv::Mat& screen,
                                                       const std::string& prompt_tpl,
                                                       const std::string& glyph_tpl,
                                                       int* candidate_count) {
  if (candidate_count) *candidate_count = 0;
  if (prompt_tpl.empty() || !_h_exists(prompt_tpl)) return std::nullopt;
  std::vector<Match> candidates =
      harvest_vision_.find_all(screen, prompt_tpl, 0, 0, screen.cols, screen.rows, 16);
  if (candidate_count) *candidate_count = static_cast<int>(candidates.size());
  if (candidates.empty()) return std::nullopt;
  if (!_h_exists(glyph_tpl) || screen.empty()) {
    return candidates.front();
  }

  std::optional<Match> best;
  double best_error = 1e9;
  for (const auto& cand : candidates) {
    const int x1 = cand.x + 10;
    const int y1 = cand.y;
    const int x2 = cand.x + 60;
    const int y2 = cand.y + 46;
    const double err = harvest_vision_.glyph_error(screen, glyph_tpl, x1, y1, x2, y2);
    if (err < best_error) {
      best_error = err;
      best = cand;
    }
  }
  constexpr double kMaxGlyphError = 45.0;
  if (best && best_error <= kMaxGlyphError) return best;
  return std::nullopt;
}

std::optional<int> HarvestBot::_h_ocr_vitality_remaining(const cv::Mat& screen) {
  auto lines = ocr_crop_scaled(ocr_, screen, 0.35, 0.05, 0.70, 0.12, 3.0);
  if (!lines || lines->empty()) return std::nullopt;
  std::vector<int> preferred;
  for (const auto& line : *lines) {
    std::string lower = line.text;
    for (char& c : lower) {
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    const bool is_vitality_line =
        lower.find("vital") != std::string::npos || lower.find("vit") != std::string::npos ||
        line.text.find("เหลือ") != std::string::npos;
    if (!is_vitality_line) continue;
    auto nums = extract_integers(line.text);
    preferred.insert(preferred.end(), nums.begin(), nums.end());
  }
  if (!preferred.empty()) return preferred.back();
  return std::nullopt;
}

std::optional<std::pair<int, int>> HarvestBot::_h_ocr_gather_vitality(const cv::Mat& screen) {
  auto lines = ocr_crop_scaled(ocr_, screen, 0.30, 0.58, 0.72, 0.72, 3.0);
  if (!lines || lines->empty()) return std::nullopt;
  std::vector<int> preferred;
  std::vector<int> all;
  for (const auto& line : *lines) {
    std::string lower = line.text;
    for (char& c : lower) {
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    auto nums = extract_integers(line.text);
    all.insert(all.end(), nums.begin(), nums.end());
    if (lower.find("vital") != std::string::npos || lower.find("vit") != std::string::npos) {
      preferred.insert(preferred.end(), nums.begin(), nums.end());
    }
  }
  const auto& nums = preferred.size() >= 2 ? preferred : all;
  if (nums.size() >= 2) return std::make_pair(nums[0], nums[1]);
  return std::nullopt;
}

bool HarvestBot::_h_maximize_gather_quantity(const cv::Mat& screen, const Match& confirm_m) {
  if (screen.empty() || screen.type() != CV_8UC3) return false;
  // confirm_m is the left edge of the blue confirm button (sidecar
  // click_offset [146,38]); the enabled blue "+" button sits at (+278,-110)
  // from that match origin. Tapping it stops having any effect once the game
  // reaches the maximum count allowed by remaining Vitality (floor division).
  const int plus_x = confirm_m.x + 278;
  const int plus_y = confirm_m.y - 110;
  if (plus_x < 20 || plus_y < 20 || plus_x >= screen.cols - 20 || plus_y >= screen.rows - 20) {
    return false;
  }
  if (!plus_button_blue(screen, plus_x, plus_y)) return false;

  constexpr int kBatch = 4;
  constexpr int kMaxTaps = 600;
  int taps = 0;
  bool tapped = false;
  while (taps < kMaxTaps) {
    if (!_can_act_on_game()) break;
    for (int i = 0; i < kBatch && taps < kMaxTaps; ++i) {
      device_.tap(plus_x, plus_y);
      ++taps;
      tapped = true;
    }
    sleep_seconds(0.05);
    cv::Mat latest;
    try {
      latest = grab();
    } catch (...) {
      break;
    }
    if (!plus_button_blue(latest, plus_x, plus_y)) break;
  }
  if (tapped) {
    harvest_logger().info("bot.harvest",
                          "เพิ่มจำนวนรวบรวมสูงสุดตาม Vitality (หารลงตัว)");
  }
  return tapped;
}

bool HarvestBot::_h_tap(const Match& match, const std::string& name) {
  if (!_can_act_on_game()) return false;
  std::optional<std::pair<int, int>> offset;
  try {
    offset = harvest_vision_.click_offset(name);
  } catch (...) {
    offset = std::nullopt;
  }
  int x = 0;
  int y = 0;
  if (offset) {
    x = match.x + offset->first;
    y = match.y + offset->second;
  } else {
    const auto center = match.center();
    x = center.first;
    y = center.second;
  }
  harvest_logger().info("bot.harvest", "tap " + name + " ที่ (" + std::to_string(x) + ", " +
                                             std::to_string(y) + ") score=" +
                                             format_score(match.score));
  device_.tap(x, y);
  sleep_human();
  return true;
}

bool HarvestBot::_h_click(const cv::Mat& screen, const std::optional<std::string>& name,
                          std::map<std::string, double>& cooldowns, const std::string& key,
                          double delay, const std::string& label) {
  auto cooldown = [&](const std::string& k) {
    auto it = cooldowns.find(k);
    return it == cooldowns.end() ? 0.0 : it->second;
  };
  if (!name || name->empty() || now_sec() < cooldown(key)) return false;
  if (now_sec() < cooldown("_nav")) return false;
  auto m = _h_find(screen, name);
  if (!m) return false;
  if (_h_tap(*m, *name)) {
    const double now = now_sec();
    const double wait = std::max(0.0, delay);
    cooldowns[key] = now + wait;
    cooldowns["_nav"] = now + wait;
    _emit("navigating", label + " (" + *name + ")");
    return true;
  }
  return false;
}

int HarvestBot::task_harvest(std::optional<int> max_cycles,
                             std::function<bool()> stop_check) {
  const HarvestItem* item = get_item(hcfg_.selected_item);
  if (item == nullptr) {
    throw HarvestValueError("ยังไม่ได้เลือกไอเทมสำหรับโหมด Harvest");
  }
  const std::string category = item->category;
  const std::string item_tpl = item->template_name;
  const std::string glyph_tpl = "label_icons/" + item->category + "/" + item->name;
  const auto start_tpl = nav_template_name(hcfg_, "start", category);
  const auto tab_tpl = nav_template_name(hcfg_, "tab", category);
  const auto life_tpl = nav_template_name(hcfg_, "life_jobs");
  const auto menu_tpl = nav_template_name(hcfg_, "menu_open");
  const auto prompt_tpl = nav_template_name(hcfg_, "gather_prompt");
  const auto confirm_tpl = nav_template_name(hcfg_, "confirm");

  if (!_h_exists(item_tpl)) {
    throw HarvestFileNotFound("ไม่พบ template ไอเทม '" + item_tpl + "' ใน " +
                              path_to_utf8(harvest_vision_.templates_dir()));
  }
  if (!_h_exists(start_tpl)) {
    throw HarvestFileNotFound("ไม่พบ template ปุ่มเริ่ม '" + opt_py_str(start_tpl) + "' ใน " +
                              path_to_utf8(harvest_vision_.templates_dir()) +
                              " (แคปหน้าจอปุ่มเริ่มของหมวดนี้ก่อน)");
  }

  cycles_ = 0;
  stop_requested_ = false;
  running_ = true;
  vitality_exhausted_ = false;
  bool item_prepared = false;
  bool attempt_active = false;
  bool left_start_screen = false;
  bool prompt_tapped_in_attempt = false;
  std::optional<std::pair<int, int>> prompt_last_pos;
  int prompt_stable_frames = 0;
  double prompt_first_seen = 0.0;
  bool auto_gathering = false;
  bool attempt_had_confirm = false;
  int gather_vitality_cost = 0;
  double next_vitality_check = 0.0;
  bool vitality_ocr_warned = false;
  std::map<std::string, double> cooldowns;
  const double interval = std::max(0.05, hcfg_.detect_interval);
  const double vitality_poll = std::max(0.05, std::min(1.0, interval));
  const double prompt_delay = std::max(0.0, hcfg_.item_tap_delay);
  const double confirm_delay = std::max(0.0, hcfg_.confirm_delay);
  // If the start button is still on screen after this delay, the tap was
  // swallowed by the UI transition (e.g. item tooltip still opening). Retry
  // the start tap instead of waiting forever for the screen to change.
  const double start_retry_delay =
      std::max(0.5, std::max(0.0, hcfg_.start_cooldown));

  auto cooldown = [&](const std::string& k) {
    auto it = cooldowns.find(k);
    return it == cooldowns.end() ? 0.0 : it->second;
  };

  const std::string max_text =
      (max_cycles && *max_cycles != 0) ? std::to_string(*max_cycles) : "ไม่จำกัด";
  harvest_logger().info(
      "bot.harvest", "เริ่ม harvest: " + item->label + " (instance=" +
                         std::to_string(hcfg_.instance) + ", max_cycles=" + max_text + ")");
  {
    Json extra = Json::object();
    extra["cycles"] = 0;
    _emit("running", "เริ่มเก็บเกี่ยว: " + item->label, extra);
  }

  while (running_ && !stop_requested_) {
    if (stop_check && stop_check()) {
      harvest_logger().info("bot.harvest", "พบ stop flag -> หยุด harvest");
      _emit("stopping", "กำลังหยุดตามคำสั่ง...");
      break;
    }
    if (!ensure_game_foreground()) {
      sleep_seconds(0.2);
      continue;
    }

    cv::Mat screen;
    try {
      screen = grab();
    } catch (const std::exception& e) {
      harvest_logger().warning("bot.harvest",
                               "แคปหน้าจอไม่สำเร็จ: " + std::string(e.what()));
      sleep_seconds(0.5);
      continue;
    } catch (...) {
      harvest_logger().warning("bot.harvest", "แคปหน้าจอไม่สำเร็จ: unknown error");
      sleep_seconds(0.5);
      continue;
    }

    if (!_is_landscape(screen)) {
      sleep_seconds(0.25);
      continue;
    }

    if (auto_gathering) {
      // After confirming the max gather quantity the game runs the whole
      // batch automatically. Do not touch anything until remaining Vitality
      // drops below the per-gather cost.
      if (handle_popups(screen, {}, true)) continue;
      if (start_tpl && !start_tpl->empty() && _h_find(screen, *start_tpl)) {
        harvest_logger().info(
            "bot.harvest",
            "กลับสู่หน้า Life Jobs หลังเก็บเกี่ยวอัตโนมัติ -> จบการเก็บเกี่ยว");
        Json extra = Json::object();
        extra["cycles"] = cycles_;
        _emit("stopped", "จบการเก็บเกี่ยวอัตโนมัติ (กลับหน้า Life Jobs)", extra);
        auto_gathering = false;
        vitality_exhausted_ = true;
        break;
      }
      if (now_sec() >= next_vitality_check) {
        next_vitality_check = now_sec() + vitality_poll;
        auto vit = _h_ocr_vitality_remaining(screen);
        const int cost = gather_vitality_cost > 0 ? gather_vitality_cost : 10;
        if (vit) {
          if (*vit < cost) {
            harvest_logger().info(
                "bot.harvest",
                "Vitality เหลือ " + std::to_string(*vit) + " < ค่าใช้ต่อครั้ง " +
                    std::to_string(cost) + " -> จบการเก็บเกี่ยวอัตโนมัติ");
            Json extra = Json::object();
            extra["cycles"] = cycles_;
            _emit("stopped", "Vitality ไม่พอสำหรับเก็บเกี่ยวต่อ", extra);
            auto_gathering = false;
            vitality_exhausted_ = true;
            break;
          }
        } else if (!vitality_ocr_warned) {
          vitality_ocr_warned = true;
          harvest_logger().warning("bot.harvest",
                                   "อ่านค่า Vitality จาก HUD ไม่ได้ระหว่างรอ auto-gather");
        }
      }
      sleep_seconds(interval);
      continue;
    }

    if (!attempt_active && handle_popups(screen, {}, true)) continue;

    if (handle_interrupt_prompt(screen)) continue;
    if (handle_death_screen(screen)) continue;

    std::optional<Match> stop_hit;
    for (const auto& stop_name : hcfg_.stop_templates) {
      stop_hit = _h_find(screen, stop_name);
      if (stop_hit) break;
    }
    if (stop_hit) {
      harvest_logger().info("bot.harvest", "หยุดเพราะพบ template: " + stop_hit->name);
      _emit("stopped", "หยุดเพราะพบเงื่อนไขหยุด: " + stop_hit->name);
      break;
    }

    auto start_m = _h_find(screen, start_tpl);

    if (attempt_active && ocr_ != nullptr && !start_m && now_sec() >= cooldown("walk") &&
        now_sec() >= cooldown("attempt_vit_check")) {
      cooldowns["attempt_vit_check"] = now_sec() + 1.0;
      auto vit = _h_ocr_vitality_remaining(screen);
      const int cost = gather_vitality_cost > 0 ? gather_vitality_cost : 10;
      if (vit && *vit < cost) {
        harvest_logger().info(
            "bot.harvest",
            "Vitality เหลือ " + std::to_string(*vit) + " < ค่าใช้ต่อครั้ง " +
                std::to_string(cost) + " -> หมดแต้ม เปลี่ยนบัญชี");
        Json extra = Json::object();
        extra["cycles"] = cycles_;
        _emit("stopped", "Vitality ไม่พอสำหรับเก็บเกี่ยวต่อ", extra);
        vitality_exhausted_ = true;
        break;
      }
    }

    if (attempt_active && !start_m) {
      left_start_screen = true;
    }

    bool retrying_start = false;
    if (start_m) {
      if (attempt_active) {
        if (!left_start_screen) {
          if (now_sec() < cooldown("start_retry")) {
            sleep_seconds(0.2);
            continue;
          }
          // The start button is still visible after the tap -> the game
          // ignored it (for example it arrived while the item detail panel
          // was still opening). Retry without counting a new cycle.
          harvest_logger().warning(
              "bot.harvest",
              "ปุ่มเริ่มยังแสดงอยู่หลังกด -> ลองกดเริ่มเก็บเกี่ยวซ้ำ (รอบที่ " +
                  std::to_string(cycles_) + ")");
          attempt_active = false;
          left_start_screen = false;
          item_prepared = true;
          retrying_start = true;
        } else {
          attempt_active = false;
          left_start_screen = false;
          if (max_cycles && *max_cycles != 0 && cycles_ >= *max_cycles) {
            harvest_logger().info("bot.harvest", "ครบจำนวนรอบ " + std::to_string(*max_cycles));
            Json extra = Json::object();
            extra["cycles"] = cycles_;
            // Start press came back to Life Jobs without ever reaching the
            // gather confirmation (e.g. Vitality was already below cost).
            if (!attempt_had_confirm) vitality_exhausted_ = true;
            _emit("stopped", "จบครบ " + std::to_string(*max_cycles) + " รอบ", extra);
            break;
          }
        }
      }

      if (now_sec() < cooldown("start")) {
        sleep_seconds(0.15);
        continue;
      }

      if (!item_prepared) {
        auto item_m = _h_find_item(screen, item_tpl);
        if (item_m && now_sec() >= cooldown("item")) {
          if (_h_tap(*item_m, item_tpl)) {
            const double now = now_sec();
            item_prepared = true;
            cooldowns["item"] = now + std::max(0.0, hcfg_.item_tap_delay);
            // Give the item selection/detail panel animation time to settle
            // before pressing start (prevents the start tap being dropped).
            cooldowns["start"] = now + std::max(0.0, hcfg_.item_tap_delay);
            _emit("selecting", "เลือกไอเทม: " + item->label);
            continue;
          }
        }
        if (!item_m && now_sec() >= cooldown("item_warn")) {
          cooldowns["item_warn"] = now_sec() + 3.0;
          harvest_logger().warning(
              "bot.harvest",
              "ไม่พบไอเทม '" + item->label + "' ในช่องไอเทม -> รอเลือกไอเทมก่อนกดเริ่ม");
        }
        // Never press start while the requested item has not been selected.
        sleep_seconds(interval);
        continue;
      }

      if (start_tpl && _h_tap(*start_m, *start_tpl)) {
        const double now = now_sec();
        if (!retrying_start) {
          ++cycles_;
          harvest_logger().info("bot.harvest",
                                "กดเริ่มเก็บเกี่ยวครั้งที่ " + std::to_string(cycles_) + " (" +
                                    item->label + ")");
        } else {
          harvest_logger().warning("bot.harvest",
                                   "กดปุ่มเริ่มซ้ำสำเร็จ (รอบที่ " + std::to_string(cycles_) + ")");
        }
        item_prepared = false;
        attempt_active = true;
        attempt_had_confirm = false;
        left_start_screen = false;
        prompt_tapped_in_attempt = false;
        prompt_last_pos.reset();
        prompt_stable_frames = 0;
        prompt_first_seen = 0.0;
        cooldowns["start"] = now + std::max(0.0, hcfg_.start_cooldown);
        cooldowns["start_retry"] = now + start_retry_delay;
        // Character auto-runs to the gathering spot after pressing start; give
        // it this grace period before accepting a field gather prompt.
        cooldowns["walk"] = now + std::max(0.0, hcfg_.start_cooldown);
        Json extra = Json::object();
        extra["cycles"] = cycles_;
        _emit("harvesting",
              "เริ่มเก็บเกี่ยวครั้งที่ " + std::to_string(cycles_) + ": " + item->label, extra);
        continue;
      }
    }

    // Field prompts/confirm popups belong to an attempt that was started from
    // Life Jobs. Ignore leftovers while attempt_active is false (e.g. worker
    // restarted while the character is still standing at the gathering spot)
    // so we navigate to Life Jobs, pick the configured item and press start.
    if (attempt_active) {
      auto confirm_m = _h_find(screen, confirm_tpl);
      if (confirm_m) {
        if (now_sec() < cooldown("confirm")) {
          sleep_seconds(0.15);
          continue;
        }
        if (auto pair = _h_ocr_gather_vitality(screen)) {
          if (pair->first > 0) {
            gather_vitality_cost = pair->first;
          }
        }
        _h_maximize_gather_quantity(screen, *confirm_m);
        if (_h_tap(*confirm_m, *confirm_tpl)) {
          const double now = now_sec();
          cooldowns["confirm"] = now + confirm_delay;
          cooldowns["prompt"] = now + confirm_delay;
          auto_gathering = (ocr_ != nullptr);
          attempt_had_confirm = true;
          vitality_ocr_warned = false;
          next_vitality_check = now + vitality_poll;
          harvest_logger().info("bot.harvest", "ยืนยันการเก็บเกี่ยว (" + item->label + ")");
          if (auto_gathering) {
            harvest_logger().info(
                "bot.harvest",
                "เริ่มรอเก็บเกี่ยวอัตโนมัติ จนกว่า Vitality < " +
                    std::to_string(gather_vitality_cost > 0 ? gather_vitality_cost : 10));
          }
          Json extra = Json::object();
          extra["cycles"] = cycles_;
          _emit("harvesting", "ยืนยันการเก็บเกี่ยว: " + item->label, extra);
          continue;
        }
      }

      int prompt_candidates = 0;
      const std::string prompt_name = prompt_tpl ? *prompt_tpl : std::string();
      auto prompt_m =
          prompt_name.empty()
              ? std::nullopt
              : _h_find_gather_prompt(screen, prompt_name, glyph_tpl, &prompt_candidates);
      if (prompt_m) {
        if (now_sec() < cooldown("prompt")) {
          sleep_seconds(0.15);
          continue;
        }
        if (!prompt_tapped_in_attempt) {
          // Wait until the character finishes walking to the node: the
          // floating gather label keeps moving while running, so require the
          // matched position to stay put for 3 consecutive observations and
          // respect the post-start walk grace period. Fall back after 8s so a
          // jittery/multiple-label scene can never deadlock the loop.
          const auto center = prompt_m->center();
          if (prompt_last_pos &&
              std::abs(center.first - prompt_last_pos->first) <= 16 &&
              std::abs(center.second - prompt_last_pos->second) <= 16) {
            ++prompt_stable_frames;
          } else {
            prompt_stable_frames = 0;
          }
          prompt_last_pos = center;
          const double now = now_sec();
          if (prompt_first_seen <= 0.0) prompt_first_seen = now;
          const bool settled = prompt_stable_frames >= 2;
          const bool walk_ok = now >= cooldown("walk");
          const bool fallback = now - prompt_first_seen >= 8.0;
          if (!walk_ok || (!settled && !fallback)) {
            sleep_seconds(interval);
            continue;
          }
        }
        if (_h_tap(*prompt_m, *prompt_tpl)) {
          prompt_tapped_in_attempt = true;
          cooldowns["prompt"] = now_sec() + prompt_delay;
          harvest_logger().info("bot.harvest", "กดแถบเก็บเกี่ยว: " + item->label);
          Json extra = Json::object();
          extra["cycles"] = cycles_;
          _emit("harvesting", "กำลังเก็บเกี่ยว: " + item->label, extra);
          continue;
        }
      } else if (!prompt_tapped_in_attempt) {
        prompt_last_pos.reset();
        prompt_stable_frames = 0;
        prompt_first_seen = 0.0;
        const double now = now_sec();
        if (prompt_candidates > 0 && now >= cooldown("prompt_warn")) {
          cooldowns["prompt_warn"] = now + 5.0;
          harvest_logger().warning(
              "bot.harvest",
              "พบป้าย gather_prompt " + std::to_string(prompt_candidates) + " ป้าย แต่ไม่ใช่ของ '" +
                  item->label + "' (ข้ามป้ายไอเทมอื่น)");
        }
      }
    }

    if (handle_popups(screen, {}, true)) continue;

    if (!attempt_active) {
      auto item_m = _h_find_item(screen, item_tpl);
      if (item_m && now_sec() >= cooldown("item")) {
        if (_h_tap(*item_m, item_tpl)) {
          const double now = now_sec();
          item_prepared = true;
          cooldowns["item"] = now + std::max(0.0, hcfg_.item_tap_delay);
          cooldowns["start"] = now + std::max(0.0, hcfg_.item_tap_delay);
          _emit("selecting", "เลือกไอเทม: " + item->label);
          continue;
        }
      }

      const double nav_delay = std::max(0.0, hcfg_.nav_delay);
      if (_h_click(screen, tab_tpl, cooldowns, "tab", nav_delay, "เลือกหัวข้อ")) continue;
      if (_h_click(screen, life_tpl, cooldowns, "life_jobs", nav_delay, "เปิด Life Jobs")) continue;
      if (_h_click(screen, menu_tpl, cooldowns, "menu_open", nav_delay, "เปิดเมนู")) continue;
    }

    sleep_seconds(interval);
  }

  running_ = false;
  harvest_logger().info("bot.harvest",
                        "จบ task_harvest หลังกดเริ่ม " + std::to_string(cycles_) + " ครั้ง");
  return cycles_;
}

}  // namespace hail_hydra
