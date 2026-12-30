// Port of class choice / class check / account switch / login flow / OCR
// server selection handlers from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"
#include "core/time_util.h"
#include "ocr/ocr.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <unordered_map>
#include <vector>

namespace hail_hydra {

using bot_detail::fmt;
using bot_detail::json_py_str;
using bot_detail::json_to_int;
using bot_detail::json_truthy;
using bot_detail::json_truthy_str_or_empty;
using bot_detail::strip_ws;

namespace {

struct LoginLayout {
  cv::Point user;
  cv::Point pass;
  cv::Point submit;
  cv::Point close;
};

// หาตำแหน่งช่องบัญชี/รหัสผ่าน/ปุ่มล็อกอิน/ปุ่ม X จากภาพหน้า login โดยตรง
// (รองรับเครื่องที่ scale/ตำแหน่งหน้าต่าง login ไม่เท่ากัน — ไม่ยึดพิกัด 1600x900 คงที่)
std::optional<LoginLayout> detect_login_layout(const cv::Mat& screen) {
  if (screen.empty() || screen.cols < 200 || screen.rows < 120) return std::nullopt;
  cv::Mat bgr;
  if (screen.channels() == 3) {
    bgr = screen;
  } else if (screen.channels() == 4) {
    cv::cvtColor(screen, bgr, cv::COLOR_BGRA2BGR);
  } else if (screen.channels() == 1) {
    cv::cvtColor(screen, bgr, cv::COLOR_GRAY2BGR);
  } else {
    return std::nullopt;
  }

  // ย่อภาพเพื่อให้ตรวจจับเร็วและไม่ผูกกับความละเอียดหน้าจอ
  const double target_w = 480.0;
  const double s = std::min(1.0, target_w / static_cast<double>(bgr.cols));
  cv::Mat small;
  cv::resize(bgr, small, cv::Size(), s, s, cv::INTER_AREA);
  const int W = small.cols;
  const int H = small.rows;
  const double total = static_cast<double>(W) * static_cast<double>(H);

  struct Blob {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int area = 0;
    double cx = 0.0;
    double cy = 0.0;
  };

  auto components = [&](const cv::Mat& mask) {
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat cent;
    const int n = cv::connectedComponentsWithStats(mask, labels, stats, cent, 8, CV_32S);
    std::vector<Blob> out;
    for (int i = 1; i < n; ++i) {
      Blob b;
      b.x = stats.at<int>(i, cv::CC_STAT_LEFT);
      b.y = stats.at<int>(i, cv::CC_STAT_TOP);
      b.w = stats.at<int>(i, cv::CC_STAT_WIDTH);
      b.h = stats.at<int>(i, cv::CC_STAT_HEIGHT);
      b.area = stats.at<int>(i, cv::CC_STAT_AREA);
      b.cx = cent.at<double>(i, 0);
      b.cy = cent.at<double>(i, 1);
      out.push_back(b);
    }
    return out;
  };

  // ช่องกรอก 2 ช่องเป็นสี่เหลี่ยมสีขาวขนาดใหญ่ เรียงซ้อนกันแนวตั้ง
  cv::Mat white_mask;
  cv::inRange(small, cv::Scalar(246, 246, 246), cv::Scalar(255, 255, 255), white_mask);
  std::vector<Blob> whites;
  for (const auto& b : components(white_mask)) {
    if (b.area < total * 0.010) continue;
    if (b.w < static_cast<int>(W * 0.16) || b.h < static_cast<int>(H * 0.03)) continue;
    if (static_cast<double>(b.w) / std::max(1, b.h) < 3.0) continue;
    whites.push_back(b);
  }
  const Blob* user_b = nullptr;
  const Blob* pass_b = nullptr;
  double best_pair = 0.0;
  for (size_t i = 0; i < whites.size(); ++i) {
    for (size_t j = i + 1; j < whites.size(); ++j) {
      const Blob& a = whites[i];
      const Blob& b = whites[j];
      if (std::abs(a.cx - b.cx) > W * 0.06) continue;
      if (a.cx > W * 0.62) continue;
      const double wr = static_cast<double>(a.w) / std::max(1, b.w);
      if (wr < 0.72 || wr > 1.38) continue;
      if (std::abs(a.cy - b.cy) < std::max(a.h, b.h) * 1.05) continue;
      const double score = static_cast<double>(a.area) + static_cast<double>(b.area);
      if (score > best_pair) {
        best_pair = score;
        user_b = a.cy < b.cy ? &a : &b;
        pass_b = a.cy < b.cy ? &b : &a;
      }
    }
  }
  if (!user_b || !pass_b) return std::nullopt;
  const double fw = (user_b->w + pass_b->w) * 0.5;
  const double fh = (user_b->h + pass_b->h) * 0.5;
  const double fx = user_b->x;

  // ปุ่มล็อกอินสีน้ำเงิน/ม่วงอมฟ้า อยู่ใต้ช่องรหัสผ่านและกว้างพอ ๆ กับช่องกรอก
  cv::Mat blue_mask;
  cv::inRange(small, cv::Scalar(170, 75, 55), cv::Scalar(255, 165, 145), blue_mask);
  Blob submit_val;
  bool has_submit = false;
  for (const auto& b : components(blue_mask)) {
    if (b.area < total * 0.006) continue;
    const double wratio = static_cast<double>(b.w) / fw;
    if (wratio < 0.65 || wratio > 1.35) continue;
    const double hratio = static_cast<double>(b.h) / fh;
    if (hratio < 0.5 || hratio > 1.6) continue;
    if (std::abs(b.cx - user_b->cx) > W * 0.08) continue;
    if (b.cy <= pass_b->cy) continue;
    if (!has_submit || b.area > submit_val.area) {
      submit_val = b;
      has_submit = true;
    }
  }
  if (!has_submit) return std::nullopt;
  const Blob* submit_b = &submit_val;

  LoginLayout layout;
  layout.user = cv::Point(static_cast<int>(std::lround((user_b->x + user_b->w * 0.5) / s)),
                          static_cast<int>(std::lround((user_b->y + user_b->h * 0.5) / s)));
  layout.pass = cv::Point(static_cast<int>(std::lround((pass_b->x + pass_b->w * 0.5) / s)),
                          static_cast<int>(std::lround((pass_b->y + pass_b->h * 0.5) / s)));
  layout.submit =
      cv::Point(static_cast<int>(std::lround((submit_b->x + submit_b->w * 0.5) / s)),
                static_cast<int>(std::lround((submit_b->y + submit_b->h * 0.5) / s)));

  // ปุ่ม X อยู่มุมขวาบนของหน้าต่าง คำนวณจากกรอบช่องกรอก (อัตราส่วนคงที่ทุก scale)
  int close_x = static_cast<int>(std::lround((fx + fw * 1.885) / s));
  int close_y = static_cast<int>(std::lround((user_b->y - fh * 1.45) / s));
  // ขัดเกลาด้วยการหาตัวอักษร X สีเข้มในบริเวณนั้น ถ้ามี
  {
    const int pad_x = static_cast<int>(fw * 0.22 / s);
    const int pad_y = static_cast<int>(fh * 0.45 / s);
    const int rx1 = std::max(0, close_x - pad_x);
    const int ry1 = std::max(0, close_y - pad_y);
    const int rx2 = std::min(bgr.cols, close_x + pad_x);
    const int ry2 = std::min(bgr.rows, close_y + pad_y);
    if (rx2 > rx1 && ry2 > ry1) {
      cv::Mat roi = bgr(cv::Rect(rx1, ry1, rx2 - rx1, ry2 - ry1));
      cv::Mat gray;
      cv::cvtColor(roi, gray, cv::COLOR_BGR2GRAY);
      cv::Mat dark;
      cv::threshold(gray, dark, 135, 255, cv::THRESH_BINARY_INV);
      cv::Mat labels;
      cv::Mat stats;
      cv::Mat cent;
      const int n = cv::connectedComponentsWithStats(dark, labels, stats, cent, 8, CV_32S);
      double best_area = 0.0;
      cv::Point best_pt;
      for (int i = 1; i < n; ++i) {
        const double area = stats.at<int>(i, cv::CC_STAT_AREA);
        const int w = stats.at<int>(i, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(i, cv::CC_STAT_HEIGHT);
        if (area < 8.0 || area > 1200.0) continue;
        if (w > pad_x * 1.5 || h > pad_y * 1.5) continue;
        if (area > best_area) {
          best_area = area;
          best_pt = cv::Point(rx1 + static_cast<int>(std::lround(cent.at<double>(i, 0))),
                              ry1 + static_cast<int>(std::lround(cent.at<double>(i, 1))));
        }
      }
      if (best_area > 0.0) {
        close_x = best_pt.x;
        close_y = best_pt.y;
      }
    }
  }
  layout.close = cv::Point(close_x, close_y);
  return layout;
}

// Faithful port of difflib.SequenceMatcher(None, a, b).ratio() for the short
// normalized strings used by the OCR server-name matching.
class SequenceMatcherRatio {
 public:
  SequenceMatcherRatio(const std::string& a, const std::string& b) : a_(a), b_(b) {
    for (size_t j = 0; j < b_.size(); ++j) {
      const unsigned char c = static_cast<unsigned char>(b_[j]);
      b2j_[c].push_back(static_cast<int>(j));
    }
  }

  double ratio() const {
    const size_t matches = matching_blocks_length();
    const size_t total = a_.size() + b_.size();
    if (total == 0) return 1.0;
    return 2.0 * static_cast<double>(matches) / static_cast<double>(total);
  }

 private:
  struct Block {
    int a;
    int b;
    int size;
  };

  std::array<int, 3> find_longest_match(int alo, int ahi, int blo, int bhi) const {
    std::unordered_map<int, int> j2len;
    int best_i = alo;
    int best_j = blo;
    int best_size = 0;
    for (int i = alo; i < ahi; ++i) {
      std::unordered_map<int, int> newj2len;
      const auto it =
          b2j_.find(static_cast<unsigned char>(a_[static_cast<size_t>(i)]));
      if (it != b2j_.end()) {
        for (const int j : it->second) {
          if (j < blo) continue;
          if (j >= bhi) break;
          const auto prev = j2len.find(j - 1);
          const int k = (prev == j2len.end() ? 0 : prev->second) + 1;
          newj2len[j] = k;
          if (k > best_size) {
            best_i = i - k + 1;
            best_j = j - k + 1;
            best_size = k;
          }
        }
      }
      j2len = std::move(newj2len);
    }
    return {best_i, best_j, best_size};
  }

  size_t matching_blocks_length() const {
    std::vector<Block> blocks;
    std::vector<std::array<int, 4>> queue;
    queue.push_back({0, static_cast<int>(a_.size()), 0, static_cast<int>(b_.size())});
    while (!queue.empty()) {
      const std::array<int, 4> q = queue.back();
      queue.pop_back();
      const int alo = q[0], ahi = q[1], blo = q[2], bhi = q[3];
      const auto m = find_longest_match(alo, ahi, blo, bhi);
      const int i = m[0], j = m[1], k = m[2];
      if (k > 0) {
        blocks.push_back({i, j, k});
        if (alo < i && blo < j) queue.push_back({alo, i, blo, j});
        if (i + k < ahi && j + k < bhi) queue.push_back({i + k, ahi, j + k, bhi});
      }
    }
    std::sort(blocks.begin(), blocks.end(), [](const Block& x, const Block& y) {
      if (x.a != y.a) return x.a < y.a;
      if (x.b != y.b) return x.b < y.b;
      return x.size < y.size;
    });
    // Collapse adjacent equal blocks (difflib get_matching_blocks).
    std::vector<Block> non_adjacent;
    int i1 = 0;
    int j1 = 0;
    int k1 = 0;
    for (const auto& blk : blocks) {
      if (i1 + k1 == blk.a && j1 + k1 == blk.b) {
        k1 += blk.size;
      } else {
        if (k1 != 0) non_adjacent.push_back({i1, j1, k1});
        i1 = blk.a;
        j1 = blk.b;
        k1 = blk.size;
      }
    }
    if (k1 != 0) non_adjacent.push_back({i1, j1, k1});
    size_t total = 0;
    for (const auto& blk : non_adjacent) total += static_cast<size_t>(blk.size);
    return total;
  }

  const std::string& a_;
  const std::string& b_;
  std::unordered_map<unsigned char, std::vector<int>> b2j_;
};

}  // namespace

bool RagnarokBot::handle_class_choice(const cv::Mat& screen) {
  // เจอหน้าจอเลือกอาชีพ -> เลือกอาชีพที่ตั้งไว้ (คลาส 1 = นักธนู, คลาส 2 = นักดนตรี)
  // 0) กล่อง "ยืนยันเปลี่ยนคลาส" -> กดปุ่มยืนยัน (ก่อนปุ่ม X จะถูกจัดการเป็น popup_close)
  if (auto m = find_any(screen, CLASS_CONFIRM_TEMPLATES)) {
    log_info(fmt("ยืนยันเปลี่ยนคลาส ('%s')", m->name.c_str()));
    tap(*m);
    sleep_human(1.2, 2.2);
    return true;
  }
  if (auto m = find_any(screen, CLASS_CHOICE_TEMPLATES)) {
    log_info(fmt("เจอตัวเลือกอาชีพ '%s' -> เลือก!", m->name.c_str()));
    tap(*m);
    sleep_human(1.0, 2.0);
    return true;
  }
  // หน้าจอ "เปลี่ยน Class T1/T2": เลือกการ์ดอาชีพเป้าหมายก่อน แล้วค่อยกดยืนยัน
  if (auto m = find_any(screen, CLASS_PICK_TEMPLATES)) {
    log_info(fmt("เจอการ์ดอาชีพ '%s' (ยังไม่เลือก) -> คลิกเลือก", m->name.c_str()));
    tap(*m);
    sleep_human(0.8, 1.4);
    return true;
  }
  // จะกดยืนยันได้ต่อเมื่อการ์ดอาชีพเป้าหมายเปลี่ยนเป็นสถานะถูกเลือกแล้วเท่านั้น (กันเลือกอาชีพผิด)
  const bool target_selected = find_any(screen, CLASS_SELECTED_TEMPLATES).has_value();
  if (!target_selected) return false;
  if (auto m = find_any(screen, CLASS_ACCEPT_TEMPLATES)) {
    log_info(fmt("อาชีพเป้าหมายถูกเลือกแล้ว -> กดยืนยัน '%s'", m->name.c_str()));
    tap(*m);
    sleep_human(1.0, 2.0);
    return true;
  }
  return false;
}

std::string RagnarokBot::_current_account_id() {
  try {
    const Json st = _load_state();
    return json_truthy_str_or_empty(st["current_id"]);
  } catch (...) {
    return "";
  }
}

void RagnarokBot::_mark_trial_entered() {
  // บันทึกว่าบัญชีปัจจุบันเข้า Trial Dungeon แล้ว (กันเข้าซ้ำ) — เขียน state.json เฉพาะครั้งแรกต่อบัญชี
  const std::string cur = _current_account_id();
  if (cur.empty() || (_trial_marked_for.has_value() && *_trial_marked_for == cur)) return;
  const Json st = _load_state();
  Json entered = st["trial_entered_ids"].is_array() ? st["trial_entered_ids"] : Json::array();
  bool found = false;
  for (const auto& item : entered) {
    if (item.is_string() && item.get<std::string>() == cur) {
      found = true;
      break;
    }
  }
  if (!found) {
    entered.push_back(cur);
    _save_state(Json::object({{"trial_entered_ids", entered}}));
    log_info(fmt("บันทึกว่า account '%s' เข้า Trial Dungeon แล้ว (จะไม่เข้าซ้ำอีก)", cur.c_str()));
  }
  _trial_marked_for = cur;
}

void RagnarokBot::_mark_class2_done_and_switch(const std::string& reason,
                                               const std::string& message) {
  // บันทึกว่าบัญชีปัจจุบันเปลี่ยน Class 2 (Bard) เสร็จแล้ว -> เริ่มสลับบัญชีถัดไป
  _class2_done_pending = false;
  const Json st = _load_state();
  const Json cur_val = json_truthy(st["current_id"]) ? st["current_id"] : Json("");
  Json done = st["done_ids"].is_array() ? st["done_ids"] : Json::array();
  if (json_truthy(cur_val)) {
    bool found = false;
    for (const auto& item : done) {
      if (item == cur_val) {
        found = true;
        break;
      }
    }
    if (!found) done.push_back(cur_val);
  }
  _save_state(Json::object(
      {{"done_ids", done}, {"class2_pending", false}, {"last_screen", "class2_done"}}));
  const std::string label = json_truthy(cur_val) ? json_py_str(cur_val) : "(current)";
  log_info(fmt(message.c_str(), label.c_str()));
  start_account_switch(std::nullopt, reason);
}

void RagnarokBot::_on_class2_done() {
  // เรียกเมื่อตรวจพบว่าเปลี่ยน Class 2 เสร็จแล้ว (กลับเข้าหน้าเกมปกติหลังยืนยัน Bard) -> บันทึก state -> สลับบัญชี
  _mark_class2_done_and_switch(
      "class2_done",
      "Class 2 (Bard) เสร็จสมบูรณ์สำหรับบัญชี '%s' -> เริ่มขั้นตอนเปลี่ยน id");
}

void RagnarokBot::mark_current_account_done(const std::string& last_screen) {
  const Json st = _load_state();
  const std::string cur = json_truthy_str_or_empty(st["current_id"]);
  if (cur.empty()) return;
  Json done = st["done_ids"].is_array() ? st["done_ids"] : Json::array();
  bool exists = false;
  for (const auto& item : done) {
    if (json_py_str(item) == cur) {
      exists = true;
      break;
    }
  }
  if (!exists) done.push_back(cur);
  Json changes = Json::object();
  changes["done_ids"] = done;
  if (!last_screen.empty()) changes["last_screen"] = last_screen;
  _save_state(changes);
  log_info(fmt("บันทึกบัญชี '%s' ว่าเก็บเกี่ยวเสร็จแล้ว", cur.c_str()));
}

bool RagnarokBot::start_account_switch(std::optional<int> target_index,
                                       const std::string& reason) {
  // เริ่มสลับไปบัญชีถัดไปใน accounts.txt (ข้ามบัญชีที่เปลี่ยน Class 2 เสร็จแล้ว) แล้วรีสตาร์ทเกม
  std::vector<Account> accounts;
  try {
    accounts = _load_accounts();
  } catch (const std::exception& e) {
    log_error(fmt("สลับบัญชีไม่ได้: %s", e.what()));
    return false;
  }
  if (accounts.empty()) {
    log_error("สลับบัญชีไม่ได้: ไม่มีบัญชีใน accounts.txt");
    return false;
  }
  const Json st = _load_state();
  std::set<std::string> done;
  if (st["done_ids"].is_array()) {
    for (const auto& item : st["done_ids"]) done.insert(json_py_str(item));
  }
  int start = 0;
  if (target_index) {
    start = *target_index;
  } else {
    start = json_to_int(st["current_index"]) + 1;
  }
  std::optional<int> target;
  // ไล่ไปข้างหน้าอย่างเดียวจนถึงบัญชีสุดท้ายใน accounts.txt — ห้ามวนกลับไปบัญชีแรก
  for (int idx = std::max(0, start); idx < static_cast<int>(accounts.size()); ++idx) {
    if (done.count(accounts[static_cast<size_t>(idx)].id) == 0) {
      target = idx;
      break;
    }
  }
  if (!target) {
    log_info(fmt(
        "ถึงบัญชีสุดท้ายแล้ว / ไม่มีบัญชีถัดไปที่ต้องทำ (accounts.txt มี %d บัญชี) -> "
        "ปิดเกมและหยุดบอท",
        static_cast<int>(accounts.size())));
    running.store(false);
    _switch_phase.reset();
    _login_target.reset();
    invalidate_foreground_cache();
    _save_state(Json::object(
        {{"switch_phase", nullptr}, {"class2_pending", false}, {"last_screen", "all_done"}}));
    try {
      device->shell("am force-stop " + cfg.package, 15.0);
      invalidate_foreground_cache();
      log_info(fmt("ปิดเกม %s แล้ว", cfg.package.c_str()));
    } catch (const std::exception& e) {
      log_warning(fmt("สั่งปิดเกมไม่สำเร็จ: %s", e.what()));
    }
    return false;
  }
  const Account acc = accounts[static_cast<size_t>(*target)];
  _login_target = acc;
  _switch_phase = "goto_login";
  _login_submit_guard_until = 0.0;
  _login_submit_attempts = 0;
  _title_wait = 0;
  _return_login_menu_guard_until = 0.0;
  _class_check_stage.reset();
  _class_check_waits = 0;
  _class_check_misses = 0;
  _class_check_retries = 0;
  _class_check_retry_at = 0.0;
  _board_activity_clicked_at = 0.0;
  _board_activity_ignore_until = 0.0;
  _board_assignment_search_until = 0.0;
  _board_assignment_scroll_step = 0;
  invalidate_foreground_cache();
  _save_state(Json::object({{"current_index", *target},
                            {"current_id", acc.id},
                            {"target_index", *target},
                            {"switch_phase", "goto_login"},
                            {"class2_pending", false},
                            {"last_screen", "switching"}}));
  log_info(fmt("เริ่มสลับบัญชี (%s) -> บัญชี #%d: %s", reason.c_str(), *target + 1,
               acc.id.c_str()));
  log_info("จะกลับสู่หน้าล็อกอินผ่านเมนู ≡ -> ตั้งค่า -> กลับสู่หน้าล็อกอิน (ไม่ปิดเกม)");
  return true;
}

void RagnarokBot::_do_login_inputs(const cv::Mat& screen) {
  // กรอก id/pass ของบัญชีเป้าหมายในหน้าล็อกอิน แล้วกดล็อกอิน
  std::optional<Account> acc = _login_target;
  if (!acc) {
    try {
      const auto accounts = _load_accounts();
      const Json st = _load_state();
      const Json& idx_v = st["target_index"];
      if (!idx_v.is_null()) {
        const int idx = json_to_int(idx_v);
        if (idx >= 0 && idx < static_cast<int>(accounts.size())) {
          acc = accounts[static_cast<size_t>(idx)];
          _login_target = acc;
        }
      }
    } catch (const std::exception& e) {
      log_error(fmt("โหลด accounts ไม่ได้: %s", e.what()));
    }
  }
  // หาตำแหน่งช่องบัญชี/รหัสผ่าน/ปุ่มล็อกอินจากหน้าจอจริงก่อน (รองรับ UI scale ต่างกัน)
  // ถ้าหาไม่ได้ค่อย fallback พิกัดเดิม 1600x900
  const auto layout = detect_login_layout(screen);
  const std::array<int, 2> user_pt =
      layout ? std::array<int, 2>{layout->user.x, layout->user.y} : LOGIN_USER_POINT;
  const std::array<int, 2> pass_pt =
      layout ? std::array<int, 2>{layout->pass.x, layout->pass.y} : LOGIN_PASS_POINT;
  const std::array<int, 2> submit_pt =
      layout ? std::array<int, 2>{layout->submit.x, layout->submit.y} : LOGIN_SUBMIT_POINT;
  if (!acc) {
    log_warning("ไม่มีข้อมูลบัญชีสำหรับล็อกอิน -> ปิดหน้าล็อกอิน");
    const std::array<int, 2> close_pt =
        layout ? std::array<int, 2>{layout->close.x, layout->close.y} : LOGIN_CLOSE_POINT;
    tap_at(close_pt[0], close_pt[1], "ปิดหน้าล็อกอิน");
    return;
  }
  log_info(fmt("กรอกบัญชี '%s' ที่หน้าล็อกอิน", acc->id.c_str()));
  if (!_can_act_on_game()) return;
  tap_at(user_pt[0], user_pt[1], "ช่องบัญชี");
  sleep_human(0.3, 0.6);
  _clear_text();
  sleep_human(0.2, 0.4);
  _input_text(acc->id);
  sleep_human(0.3, 0.6);
  tap_at(pass_pt[0], pass_pt[1], "ช่องรหัสผ่าน");
  sleep_human(0.3, 0.6);
  _clear_text();
  sleep_human(0.2, 0.4);
  _input_text(acc->password);
  sleep_human(0.3, 0.6);
  tap_at(submit_pt[0], submit_pt[1], "ปุ่มล็อกอิน");
  sleep_human(1.2, 2.0);
  _switch_phase = "after_login";
  _login_submit_attempts += 1;
  // รอให้เกมประมวลผลล็อกอินจริงก่อน (เครื่องช้าอาจใช้หลายวินาที) ห้ามกรอกซ้ำระหว่างรอ
  _login_submit_guard_until = now_sec() + 12.0;
  invalidate_foreground_cache();
  _save_state(Json::object({{"switch_phase", "after_login"}, {"last_screen", "login_submitted"}}));
  log_info(
      fmt("ส่งข้อมูลล็อกอินบัญชี '%s' แล้ว — รอหน้า title/เลือกตัวละคร", acc->id.c_str()));
}

void RagnarokBot::_finish_account_switch() {
  const std::optional<Account>& acc = _login_target;
  const std::string label = acc ? acc->id : "(unknown)";
  log_info(fmt("สลับบัญชีสำเร็จ: เข้าเกมด้วยบัญชี '%s'", label.c_str()));
  _switch_phase.reset();
  _login_target.reset();
  _login_submit_guard_until = 0.0;
  _login_submit_attempts = 0;
  _title_wait = 0;
  _return_login_menu_guard_until = 0.0;
  _class_check_stage.reset();
  _class_check_waits = 0;
  _class_check_misses = 0;
  _class_check_retries = 0;
  _class_check_retry_at = 0.0;
  _dialogue_skips = 0;
  _stats_clicks = 0;
  _no_quest_frames = 0;
  _brave_start_tries = 0;
  _brave_cooldown_until = 0.0;
  _brave_proceed_pressed = false;
  _brave_cancel_state_seen = false;
  _board_activity_clicked_at = 0.0;
  _board_activity_ignore_until = 0.0;
  _board_assignment_search_until = 0.0;
  _board_assignment_scroll_step = 0;
  invalidate_foreground_cache();
  _save_state(Json::object({{"switch_phase", nullptr}, {"last_screen", "in_game"}}));
}

std::string RagnarokBot::_target_server_name() {
  const std::string value = cfg.server_name.empty() ? "Stormy Knight" : cfg.server_name;
  return strip_ws(value);
}

bool RagnarokBot::_title_server_is_target(const cv::Mat& screen) {
  // หน้า title อยู่เซิร์ฟเวอร์เป้าหมายตาม config.json หรือยัง
  const std::string target = _target_server_name();
  if (normalize_text(target) == "stormyknight" && _find(screen, SERVER_TITLE_TEMPLATE)) {
    return true;
  }
  const int x1 = SERVER_TITLE_OCR_CROP[0];
  const int y1 = SERVER_TITLE_OCR_CROP[1];
  const int x2 = SERVER_TITLE_OCR_CROP[2];
  const int y2 = SERVER_TITLE_OCR_CROP[3];
  const int h = screen.rows;
  const int w = screen.cols;
  const int cx1 = std::max(0, x1);
  const int cy1 = std::max(0, y1);
  const int cx2 = std::min(w, x2);
  const int cy2 = std::min(h, y2);
  if (cx2 <= cx1 || cy2 <= cy1) return false;
  cv::Mat crop = screen(cv::Rect(cx1, cy1, cx2 - cx1, cy2 - cy1));
  cv::Mat big;
  cv::resize(crop, big, cv::Size(), 3.0, 3.0, cv::INTER_CUBIC);
  for (const auto& line : ocr->recognize(big)) {
    if (_ocr_line_matches(line, target, 0.80)) return true;
  }
  return false;
}

bool RagnarokBot::_ocr_line_matches(const OcrLine& line, const std::string& target,
                                    double min_ratio) {
  const std::string norm = normalize_text(line.text);
  const std::string want = normalize_text(target);
  if (norm.empty() || want.empty()) return false;
  if (norm.find(want) != std::string::npos) return true;
  return SequenceMatcherRatio(norm, want).ratio() >= min_ratio;
}

std::optional<OcrLine> RagnarokBot::_ocr_find_line(const std::vector<OcrLine>& lines,
                                                   const std::string& target, int x_min,
                                                   int x_max) {
  std::optional<OcrLine> best;
  double best_score = 0.0;
  for (const auto& line : lines) {
    const int x = line.x;
    if (x < x_min || x > x_max) continue;
    if (_ocr_line_matches(line, target)) {
      const std::string norm = normalize_text(line.text);
      const std::string want = normalize_text(target);
      double score = SequenceMatcherRatio(norm, want).ratio();
      if (norm.find(want) != std::string::npos) score = 1.0;
      if (score > best_score) {
        best = line;
        best_score = score;
      }
    }
  }
  return best;
}

void RagnarokBot::_select_target_server() {
  // เลือกเซิร์ฟเวอร์เป้าหมายตาม config.json (server_name) ด้วยการอ่านข้อความ (OCR)
  const std::string target = _target_server_name();
  log_info(fmt("ยังไม่ได้อยู่เซิร์ฟเวอร์ '%s' -> ใช้ OCR อ่านชื่อเซิร์ฟเวอร์แล้วเลือก",
               target.c_str()));
  cv::Mat screen = grab();
  if (!_is_landscape(screen)) {
    sleep_plain(0.5);
    return;
  }
  bool modal_open = _find(screen, SERVER_SELECT_TITLE_TEMPLATE).has_value();
  if (!modal_open) {
    tap_at(SERVER_SWITCH_ICON_POINT[0], SERVER_SWITCH_ICON_POINT[1], "ปุ่มเลือกเซิร์ฟเวอร์");
    const double deadline = now_sec() + 8.0;
    while (now_sec() < deadline) {
      sleep_plain(0.5);
      screen = grab();
      if (_is_landscape(screen) && _find(screen, SERVER_SELECT_TITLE_TEMPLATE).has_value()) {
        modal_open = true;
        break;
      }
    }
    if (!modal_open) {
      log_warning("ไม่พบหน้าต่างเลือกเซิร์ฟเวอร์หลังกดปุ่ม -> จะลองใหม่รอบหน้า");
      _server_select_guard_until = now_sec() + 2.0;
      return;
    }
  }
  // อ่านแท็บซ้าย (ค่าเริ่มต้น Prontera / Morroc / Geffen) จากข้อความจริงบนจอ
  const std::vector<std::string> tabs =
      cfg.server_tabs.empty() ? SERVER_SELECT_TAB_NAMES : cfg.server_tabs;
  auto lines = ocr->recognize(screen);
  if (lines.empty()) {
    const std::string err = ocr->last_error();
    log_warning(fmt("OCR หน้าเลือกเซิร์ฟเวอร์ไม่ได้ (%s) -> จะลองใหม่รอบหน้า",
                    err.empty() ? "ไม่พบข้อความ" : err.c_str()));
    _server_select_guard_until = now_sec() + 2.0;
    return;
  }
  std::vector<std::pair<std::string, OcrLine>> tab_lines;
  for (const auto& tab_name : tabs) {
    auto line = _ocr_find_line(lines, tab_name, 60, 400);
    if (line) tab_lines.emplace_back(tab_name, *line);
  }
  if (tab_lines.empty()) {
    std::string joined;
    for (const auto& t : tabs) {
      if (!joined.empty()) joined += ", ";
      joined += t;
    }
    log_warning(fmt(
        "OCR ไม่พบแท็บเซิร์ฟเวอร์ (%s) ในหน้าต่างเลือกเซิร์ฟเวอร์ -> ลองใหม่รอบหน้า",
        joined.c_str()));
    _server_select_guard_until = now_sec() + 2.0;
    return;
  }

  for (const auto& entry : tab_lines) {
    const std::string& tab_name = entry.first;
    const OcrLine& tab_line = entry.second;
    const int tab_x = tab_line.x + tab_line.w / 2;
    const int tab_y = tab_line.y + tab_line.h / 2;
    tap_at(tab_x, tab_y, "แท็บ " + tab_name + " (ตำแหน่งจาก OCR)");
    sleep_plain(0.7);
    // เริ่มจากรายการด้านบนสุด แล้วไล่อ่าน+เลื่อนลงทีละหน้า
    if (_can_act_on_game()) {
      device->swipe(SERVER_SELECT_LIST_SCROLL_TOP[0], SERVER_SELECT_LIST_SCROLL_TOP[1],
                    SERVER_SELECT_LIST_SCROLL_TOP[2], SERVER_SELECT_LIST_SCROLL_TOP[3],
                    SERVER_SELECT_LIST_SCROLL_TOP[4]);
      sleep_plain(0.5);
    }
    for (int scroll_step = 0; scroll_step < 3; ++scroll_step) {
      screen = grab();
      if (!_is_landscape(screen)) break;
      lines = ocr->recognize(screen);
      auto hit = _ocr_find_line(lines, target, 400);
      if (hit) {
        const int cx = hit->x + hit->w / 2;
        const int cy = hit->y + hit->h / 2;
        log_info(fmt("OCR เจอเซิร์ฟเวอร์ '%s' ใต้แท็บ %s ที่ (%d, %d) -> แตะเลือก",
                     hit->text.c_str(), tab_name.c_str(), cx, cy));
        tap_at(cx, cy, "เซิร์ฟเวอร์ " + target + " (จาก OCR)");
        sleep_plain(1.2);
        _server_select_guard_until = now_sec() + 4.0;
        return;
      }
      if (scroll_step < 2) {
        if (!_can_act_on_game()) return;
        device->swipe(SERVER_SELECT_LIST_SWIPE[0], SERVER_SELECT_LIST_SWIPE[1],
                      SERVER_SELECT_LIST_SWIPE[2], SERVER_SELECT_LIST_SWIPE[3],
                      SERVER_SELECT_LIST_SWIPE[4]);
        sleep_plain(0.6);
      }
    }
  }
  log_warning(fmt("OCR อ่านครบทุกแท็บแล้วไม่พบเซิร์ฟเวอร์ '%s' -> จะลองใหม่รอบหน้า",
                  target.c_str()));
  _server_select_guard_until = now_sec() + 2.0;
}

bool RagnarokBot::handle_class_check(const cv::Mat& screen) {
  // ตรวจว่าตัวละครปัจจุบันเป็น Bard อยู่แล้วหรือไม่ (เปิดหน้า 'ข้อมูลตัวละคร' ดูป้ายอาชีพ)
  if (_switch_phase.has_value() || _class2_done_pending) return false;
  const std::string cur = _current_account_id();
  if (cur.empty() || (_class_check_done_for.has_value() && *_class_check_done_for == cur)) {
    return false;
  }
  const bool info_open = _find(screen, STATS_SCREEN_TEMPLATE).has_value();

  if (info_open) {
    if (!_class_check_stage.has_value() || *_class_check_stage != "opening") {
      // หน้าข้อมูลตัวละครเปิดจากที่อื่น (เช่น เควส Stats) -> ให้ handler ปกติจัดการต่อ
      return false;
    }
    _class_check_waits = 0;
    if (_find(screen, CLASS_BARD_BADGE_TEMPLATE).has_value()) {
      _class_check_stage.reset();
      _class_check_misses = 0;
      _class_check_done_for = cur;
      log_info(fmt("ตัวละครบัญชี '%s' เป็น Bard อยู่แล้ว -> เปลี่ยน id ทันที", cur.c_str()));
      _mark_class2_done_and_switch(
          "already_bard",
          "บัญชี '%s' เป็น Bard อยู่แล้ว -> บันทึกว่าเสร็จและเริ่มขั้นตอนเปลี่ยน id");
      return true;
    }
    // หน้าอาจยังกำลังเลื่อน/โหลดการ์ดไม่ครบ -> เช็คซ้ำอีก 2 รอบก่อนสรุปว่าไม่ใช่ Bard
    _class_check_misses += 1;
    if (_class_check_misses < 3) {
      log_info(fmt("ยังไม่เห็นป้าย Bard ในหน้าข้อมูลตัวละคร (ครั้งที่ %d/3) -> รอเช็คซ้ำ",
                   _class_check_misses));
      sleep_plain(0.5);
      return true;
    }
    _class_check_stage.reset();
    _class_check_misses = 0;
    _class_check_done_for = cur;
    log_info(fmt("ตัวละครบัญชี '%s' ยังไม่ใช่ Bard -> ปิดหน้าข้อมูลตัวละครแล้วเล่นต่อ",
                 cur.c_str()));
    tap_at(STATS_BACK_POINT[0], STATS_BACK_POINT[1], "ปิดหน้าข้อมูลตัวละคร (ตรวจอาชีพแล้ว)");
    sleep_human(0.8, 1.4);
    return true;
  }

  if (_class_check_stage.has_value() && *_class_check_stage == "opening") {
    // เพิ่งแตะรูปโปรไฟล์ไป -> รอหน้า 'ข้อมูลตัวละคร' ขึ้น (ถ้าไม่ขึ้นจะลองเปิดใหม่เรื่อย ๆ จนได้)
    _class_check_waits += 1;
    if (_class_check_waits <= 6) {
      sleep_plain(0.4);
      return true;
    }
    _class_check_stage.reset();
    _class_check_waits = 0;
    _class_check_misses = 0;
    _class_check_retries += 1;
    _class_check_retry_at = now_sec() + 2.0;
    log_warning(fmt(
        "เปิดหน้าข้อมูลตัวละครไม่สำเร็จ (ครั้งที่ %d บัญชี '%s') -> จะลองเปิดใหม่เรื่อย ๆ "
        "จนกว่าจะเปิดได้",
        _class_check_retries, cur.c_str()));
    return false;
  }

  // เริ่มตรวจเมื่ออยู่ในเกมปกติ (เห็นแผงเควส) เท่านั้น
  if (!has_quest_tracker(screen)) return false;
  if (now_sec() < _class_check_retry_at) return false;
  _class_check_stage = "opening";
  _class_check_waits = 0;
  _class_check_misses = 0;
  const std::string suffix =
      _class_check_retries != 0 ? " (ลองครั้งที่ " + std::to_string(_class_check_retries + 1) + ")"
                                : std::string();
  log_info(fmt("ตรวจอาชีพตัวละครบัญชี '%s': เปิดหน้าข้อมูลตัวละคร%s", cur.c_str(),
               suffix.c_str()));
  tap_at(CHAR_INFO_OPEN_POINT[0], CHAR_INFO_OPEN_POINT[1], "รูปโปรไฟล์ (เปิดข้อมูลตัวละคร)");
  sleep_human(0.8, 1.4);
  return true;
}

bool RagnarokBot::is_login_screen(const cv::Mat& screen) {
  if (screen.empty()) return false;
  if (detect_login_layout(screen).has_value()) return true;
  const std::vector<std::string> login_names = {
      TITLE_TAP_TEMPLATE,          TITLE_ACCOUNT_TEMPLATE,
      SERVER_SELECT_TITLE_TEMPLATE, ACCOUNT_SWITCH_TEMPLATE,
      LOGIN_WINDOW_TEMPLATE,       CHAR_SELECT_TITLE_TEMPLATE,
      CHAR_CONTINUE_TEMPLATE,      CHAR_CREATE_TITLE_TEMPLATE,
      CHAR_START_TEMPLATE,         LOGOUT_CONFIRM_BTN_TEMPLATE,
      SETTINGS_BACK_LOGIN_ROW_TEMPLATE,
  };
  return find_any(screen, login_names).has_value();
}

bool RagnarokBot::task_login(std::function<bool()> stop_check, std::string* error) {
  auto fail = [&](const std::string& message) {
    log_error(message);
    if (error) *error = message;
    return false;
  };

  const double deadline = now_sec() + 180.0;
  // If a switch was just initiated (e.g. Harvest vitality exhausted ->
  // start_account_switch), resume the active login switch instead of
  // returning early just because the current screen is still in-game.
  bool login_started = _switch_phase.has_value();
  bool first_run_checked = false;
  for (;;) {
    if (stop_check && stop_check()) {
      if (error) *error = "หยุดก่อนเข้าสู่ระบบ Harvest";
      return false;
    }
    if (_stop_requested.load()) {
      if (error) *error = "หยุดก่อนเข้าสู่ระบบ Harvest";
      return false;
    }
    if (now_sec() > deadline) {
      return fail("หมดเวลารอเข้าสู่ระบบ Harvest");
    }
    if (!ensure_game_foreground()) {
      sleep_plain(0.5);
      continue;
    }
    cv::Mat screen = grab();
    if (!_is_landscape(screen)) {
      sleep_plain(0.5);
      continue;
    }

    if (!login_started) {
      if (!first_run_checked && !_switch_phase.has_value()) {
        first_run_checked = true;
        const Json st_first = _load_state();
        if (json_to_int(st_first["current_index"]) < 0) {
          std::vector<Account> accounts_first;
          try {
            accounts_first = _load_accounts();
          } catch (...) {
          }
          if (!accounts_first.empty()) {
            log_info("เริ่มรายการ login list: เริ่มที่บัญชี #1 (id แรกของ accounts.txt)");
            if (!start_account_switch(0, "first_run")) {
              return fail("เริ่มล็อกอิน Harvest ไม่สำเร็จ: ตรวจสอบไฟล์บัญชี Harvest");
            }
            login_started = true;
            sleep_plain(0.3);
            continue;
          }
        }
      }
      if (!is_login_screen(screen)) return true;
      std::vector<Account> accounts;
      try {
        accounts = _load_accounts();
      } catch (const std::exception& e) {
        return fail(std::string("โหลดบัญชี Harvest ไม่สำเร็จ: ") + e.what());
      }
      if (accounts.empty()) {
        return fail("ไม่พบบัญชี Harvest — เพิ่มบัญชีในแท็บ Accounts ของโหมด Harvest");
      }
      const Json st = _load_state();
      int target = -1;
      const std::string cur_id = json_truthy_str_or_empty(st["current_id"]);
      if (!cur_id.empty()) {
        for (int i = 0; i < static_cast<int>(accounts.size()); ++i) {
          if (accounts[static_cast<size_t>(i)].id == cur_id) {
            target = i;
            break;
          }
        }
      }
      if (target < 0) {
        const int idx = json_to_int(st["current_index"]);
        if (idx >= 0 && idx < static_cast<int>(accounts.size())) target = idx;
      }
      if (target < 0) target = 0;
      if (!start_account_switch(target, "harvest_login")) {
        return fail("เริ่มล็อกอิน Harvest ไม่สำเร็จ: ตรวจสอบไฟล์บัญชี Harvest");
      }
      login_started = true;
      sleep_plain(0.3);
      continue;
    }

    if (!_switch_phase.has_value()) {
      log_info("เข้าสู่ระบบ Harvest สำเร็จ");
      return true;
    }
    bool acted = false;
    if (_switch_phase && *_switch_phase == "goto_login") {
      acted = handle_return_to_login(screen);
    }
    // Close notice/event popups before login handling, but only after
    // handle_return_to_login had a chance to accept logout_confirm_btn
    // (its X also matches popup_close).
    if (!acted && handle_popups(screen, {}, true).has_value()) {
      acted = true;
    }
    if (!acted) acted = handle_login_flow(screen);
    if (!_switch_phase.has_value()) {
      log_info("เข้าสู่ระบบ Harvest สำเร็จ");
      return true;
    }
    if (!acted) sleep_plain(0.5);
  }
}

bool RagnarokBot::handle_login_flow(const cv::Mat& screen) {
  // จัดการหน้า title / แผงบัญชี / หน้าล็อกอิน / เลือกตัวละคร — ใช้ทั้งตอนสลับบัญชีและตอนเปิดเกมใหม่
  // 0.25) หน้าต่าง "เลือกเซิร์ฟเวอร์" เปิดค้างอยู่ -> จัดการต่อทันที ไม่ปล่อยให้คลิกทะลุด้านหลัง
  if (_find(screen, SERVER_SELECT_TITLE_TEMPLATE).has_value()) {
    if (_switch_phase.has_value() && *_switch_phase == "goto_login") {
      // ต้องเปลี่ยนบัญชีก่อนเสมอ -> ปิดหน้าต่างเลือกเซิร์ฟเวอร์ก่อน
      log_info("เจอหน้าต่างเลือกเซิร์ฟเวอร์ตอนกำลังจะเปลี่ยนบัญชี -> ปิดก่อน");
      tap_at(SERVER_SELECT_CLOSE_POINT[0], SERVER_SELECT_CLOSE_POINT[1],
             "ปิดหน้าต่างเลือกเซิร์ฟเวอร์");
      sleep_human(0.8, 1.4);
    } else {
      _select_target_server();
    }
    return true;
  }
  // 0.5) บัญชีใหม่ที่ยังไม่มีตัวละคร: สร้างตัวละคร (ตั้งชื่อ -> กดยืนยันผ่านหน้าปรับแต่ง -> เริ่มผจญภัย)
  auto m_start = _find(screen, CHAR_START_TEMPLATE);
  if (m_start) {
    log_info("สร้างตัวละครเสร็จ -> กด 'เริ่มผจญภัย'");
    tap(*m_start);
    _char_create_named = false;
    sleep_human(1.5, 2.5);
    return true;
  }
  if (_find(screen, CHAR_CREATE_TITLE_TEMPLATE).has_value()) {
    if (!_char_create_named) {
      std::string name;
      if (_login_target) {
        name = _login_target->id;
      } else {
        const Json st = _load_state();
        const std::string cur = json_truthy_str_or_empty(st["current_id"]);
        name = cur.empty() ? "Player" : cur;
      }
      log_info(fmt("หน้าสร้างตัวละคร -> ตั้งชื่อ '%s'", name.c_str()));
      tap_at(500, 788, "ช่องชื่อตัวละคร");
      sleep_human(1.0, 1.5);
      _clear_text();
      _input_text(name);
      sleep_human(0.4, 0.7);
      tap_at(1528, 850, "ตกลงชื่อ");
      _char_create_named = true;
      sleep_human(1.0, 1.5);
    } else {
      log_info("หน้าสร้างตัวละคร -> ยืนยันการปรับแต่ง");
      tap_at(1411, 807, "ยืนยันการปรับแต่ง/สร้างตัวละคร");
      sleep_human(1.0, 1.5);
    }
    return true;
  }
  // 1) หน้าล็อกอิน (ตรวจจาก template หรือโครงสร้างช่องกรอก/ปุ่มล็อกอินบนภาพ)
  const bool login_by_template = _find(screen, LOGIN_WINDOW_TEMPLATE).has_value();
  const auto login_layout = detect_login_layout(screen);
  if (login_by_template || login_layout.has_value()) {
    if (_switch_phase.has_value() &&
        (*_switch_phase == "goto_login" || *_switch_phase == "after_login")) {
      if (*_switch_phase == "after_login" && now_sec() < _login_submit_guard_until) {
        // ส่งข้อมูลล็อกอินไปแล้ว กำลังรอเกมตอบกลับ — อย่าเคลียร์ช่อง/กดซ้ำระหว่างนี้
        sleep_plain(0.3);
        return true;
      }
      if (*_switch_phase == "after_login" && _login_submit_attempts > 0) {
        log_warning(fmt("หน้าล็อกอินยังไม่เปลี่ยนหลังส่งข้อมูลไปแล้ว (ครั้งที่ %d) -> กรอกและกดล็อกอินใหม่",
                        _login_submit_attempts));
      }
      _do_login_inputs(screen);
    } else {
      log_info("เจอหน้าล็อกอินแต่ไม่ได้อยู่ในโหมดสลับบัญชี -> ปิดหน้าต่าง");
      const std::array<int, 2> close_pt =
          login_layout ? std::array<int, 2>{login_layout->close.x, login_layout->close.y}
                       : LOGIN_CLOSE_POINT;
      tap_at(close_pt[0], close_pt[1], "ปิดหน้าล็อกอิน");
      sleep_human(0.6, 1.0);
    }
    return true;
  }
  // 2) แผงบัญชี (หน้า title)
  auto m = _find(screen, ACCOUNT_SWITCH_TEMPLATE);
  if (m) {
    if (_switch_phase.has_value() && *_switch_phase == "goto_login") {
      log_info("กด 'เปลี่ยนบัญชี'");
      tap(*m);
      sleep_human(1.0, 1.8);
    } else {
      tap_at(ACCOUNT_PANEL_CLOSE_POINT[0], ACCOUNT_PANEL_CLOSE_POINT[1], "ปิดแผงบัญชี");
      sleep_human(0.6, 1.0);
    }
    return true;
  }
  // 3) หน้าเลือกตัวละคร (ถ้าหัวข้อพลาดให้ใช้ปุ่ม 'ผจญภัยต่อ' เป็น fallback)
  const auto char_cont = _find(screen, CHAR_CONTINUE_TEMPLATE);
  if (_find(screen, CHAR_SELECT_TITLE_TEMPLATE).has_value() || char_cont.has_value()) {
    if (char_cont) {
      log_info("หน้าเลือกตัวละคร -> กด 'ผจญภัยต่อ'");
      tap(*char_cont);
      sleep_human(1.5, 2.5);
      if (_switch_phase.has_value() && *_switch_phase == "after_login") {
        _finish_account_switch();
      }
      return true;
    }
    log_warning("หน้าเลือกตัวละครแต่ไม่พบปุ่ม 'ผจญภัยต่อ' (อาจยังไม่มีตัวละครในบัญชีนี้)");
    return false;
  }
  // 4) หน้า title
  const bool title_tap = _find(screen, TITLE_TAP_TEMPLATE).has_value();
  const bool title_acc = _find(screen, TITLE_ACCOUNT_TEMPLATE).has_value();
  if (title_tap || title_acc) {
    // ตอนกำลังสลับบัญชี (goto_login) ต้องเปลี่ยนบัญชีให้เสร็จก่อน แล้วค่อยไปเลือกเซิร์ฟเวอร์ตอนล็อกอินบัญชีใหม่แล้ว
    if (_switch_phase.has_value() && *_switch_phase == "goto_login") {
      if (title_acc) {
        auto acc_btn = _find(screen, TITLE_ACCOUNT_TEMPLATE);
        log_info("หน้า title -> เปิดเมนูบัญชีเพื่อเปลี่ยน id");
        tap(*acc_btn);
        sleep_human(1.0, 1.8);
        _title_wait = 0;
      } else {
        // ไอคอนบัญชียังไม่ขึ้น (ฉาก title กำลังเปลี่ยน) -> รอแป๊บ
        _title_wait += 1;
        if (_title_wait == 1 || _title_wait == 12) {
          log_info("หน้า title: รอไอคอน 'บัญชี' ขึ้นก่อนจึงจะสลับ id ...");
        }
        sleep_plain(0.8);
      }
      return true;
    }
    // ต้องอยู่เซิร์ฟเวอร์ตามที่ตั้งใน config.json (server_name) ก่อนเข้าเกม/สร้างตัวละคร
    if (!_title_server_is_target(screen)) {
      if (now_sec() < _server_select_guard_until) {
        // เพิ่งเลือกเซิร์ฟเวอร์ไป -> รอหน้า title อัปเดตชื่อเซิร์ฟเวอร์ก่อน (กันคลิกรัว/วนซ้ำ)
        sleep_plain(0.5);
        return true;
      }
      _select_target_server();
      return true;
    }
    log_info("หน้า title -> แตะหน้าจอเพื่อไปหน้าเลือกตัวละคร");
    tap_at(TITLE_CENTER_POINT[0], TITLE_CENTER_POINT[1], "แตะหน้าจอ");
    sleep_human(1.5, 2.5);
    return true;
  }
  return false;
}

bool RagnarokBot::handle_return_to_login(const cv::Mat& screen) {
  // กำลังจะสลับบัญชี (goto_login) แต่ยังอยู่ในเกม -> ออกจากเกมด้วยเมนูในเกมแทนการปิด/เปิดเกม
  // State transition (logout flow): any cached foreground result is stale.
  invalidate_foreground_cache();
  // 1) กล่องยืนยัน "ต้องการออกจากเกมและกลับไปยังหน้าล็อกอินหรือไม่?" -> กดยืนยัน
  auto m = _find(screen, LOGOUT_CONFIRM_BTN_TEMPLATE);
  if (m) {
    log_info("กลับหน้าล็อกอิน: กด 'ยืนยัน' ในกล่องยืนยันออกจากเกม");
    tap(*m);
    sleep_human(1.2, 2.0);
    return true;
  }
  // 2) หน้าตั้งค่า -> แถว "กลับสู่หน้าล็อกอิน" กดปุ่ม "ไป"
  m = _find(screen, SETTINGS_BACK_LOGIN_ROW_TEMPLATE);
  if (m) {
    log_info("กลับหน้าล็อกอิน: หน้าตั้งค่า -> กด 'ไป' ที่ 'กลับสู่หน้าล็อกอิน'");
    tap(*m);
    sleep_human(1.0, 1.8);
    return true;
  }
  // 3) แผงเมนู ≡ -> กดปุ่ม "ตั้งค่า" มุมขวาล่าง
  const double now = now_sec();
  const bool menu_guard = now < _return_login_menu_guard_until;
  m = _find(screen, MENU_SETTINGS_BTN_TEMPLATE);
  if (m) {
    if (menu_guard) {
      sleep_plain(0.5);
      return true;
    }
    log_info("กลับหน้าล็อกอิน: กดปุ่ม 'ตั้งค่า' ในเมนู");
    tap(*m);
    _return_login_menu_guard_until = now + 2.0;
    sleep_human(1.0, 1.8);
    return true;
  }
  // 4) หน้า title / login / เลือกตัวละคร -> ให้ handle_popups + handle_login_flow จัดการตามปกติ
  const std::vector<std::string> login_screens = {
      TITLE_TAP_TEMPLATE,        TITLE_ACCOUNT_TEMPLATE,   SERVER_SELECT_TITLE_TEMPLATE,
      ACCOUNT_SWITCH_TEMPLATE,   LOGIN_WINDOW_TEMPLATE,    CHAR_SELECT_TITLE_TEMPLATE,
      CHAR_CONTINUE_TEMPLATE,    CHAR_CREATE_TITLE_TEMPLATE, CHAR_START_TEMPLATE};
  if (find_any(screen, login_screens)) return false;
  // หน้า login อาจมีพื้นหลัง/animation ต่างกันจน template ไม่ match
  // ให้ตรวจจากโครงสร้างช่องกรอก/ปุ่มล็อกอินด้วย ไม่อย่างนั้นจะค้างที่ goto_login ตลอด
  if (detect_login_layout(screen).has_value()) return false;
  // 5) ป็อปอัป/ข้อความข้ามตามปกติ (เช่น ป็อปอัปอีเวนต์หน้า title) -> ปล่อยให้ handle_popups จัดการ
  std::vector<std::string> popup_names = popup_templates;
  popup_names.push_back("tap_to_skip");
  popup_names.push_back("tap_to_skip2");
  if (find_any(screen, popup_names)) return false;
  // 6) ยังอยู่ในเกมปกติ -> เปิดเมนู ≡ (guard กันแทปซ้ำ/สลับเปิด-ปิดระหว่าง animation)
  m = _find(screen, MENU_OPEN_BTN_TEMPLATE);
  if (m) {
    if (menu_guard) {
      sleep_plain(0.5);
      return true;
    }
    log_info("กลับหน้าล็อกอิน: เปิดเมนู ≡");
    tap(*m);
    _return_login_menu_guard_until = now + 2.0;
    sleep_human(1.0, 1.8);
    return true;
  }
  // 6.5) If a sub-screen such as Life Jobs is still open, close it with the
  // top-left back arrow so the logout menu can be reached.
  m = _find(screen, GENERIC_BACK_ARROW_TEMPLATE);
  if (m) {
    log_info("กลับหน้าล็อกอิน: ปิดหน้าปัจจุบันด้วยปุ่มย้อนกลับ");
    tap(*m);
    sleep_human(0.8, 1.5);
    return true;
  }
  bool needs_menu = has_quest_tracker(screen);
  if (!needs_menu) {
    needs_menu = find_any(screen, INTERACT_TEMPLATES).has_value();
  }
  if (needs_menu) {
    if (menu_guard) {
      sleep_plain(0.5);
      return true;
    }
    log_info("กลับหน้าล็อกอิน: เปิดเมนู ≡ (จุดคงที่)");
    tap_at(MENU_OPEN_BTN_FALLBACK_POINT[0], MENU_OPEN_BTN_FALLBACK_POINT[1], "เปิดเมนู ≡");
    _return_login_menu_guard_until = now + 2.0;
    sleep_human(1.0, 1.8);
    return true;
  }
  // 7) หน้าช่วงเปลี่ยน/โหลด -> รอ (ไม่คลิกสุ่มระหว่างกลับหน้าล็อกอิน)
  sleep_plain(0.5);
  return true;
}

}  // namespace hail_hydra
