// Port of skill menu / effect select / stats screen / jigsaw handlers
// from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"
#include "core/time_util.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace hail_hydra {

using bot_detail::fmt;

std::optional<std::pair<int, int>> RagnarokBot::_find_skill_confirm_color(const cv::Mat& screen) {
  // หาปุ่มยืนยัน/แนะนำสีเหลืองมุมขวาล่างของเมนูสกิล
  int x1 = 1400;
  int y1 = 740;
  int x2 = 1600;
  int y2 = 900;
  const int h = screen.rows;
  const int w = screen.cols;
  x1 = std::max(0, x1);
  y1 = std::max(0, y1);
  x2 = std::min(w, x2);
  y2 = std::min(h, y2);
  if (x2 <= x1 || y2 <= y1) return std::nullopt;
  cv::Mat roi = screen(cv::Rect(x1, y1, x2 - x1, y2 - y1));
  cv::Mat hsv;
  cv::cvtColor(roi, hsv, cv::COLOR_BGR2HSV);
  cv::Mat mask;
  cv::inRange(hsv, cv::Scalar(10, 90, 160), cv::Scalar(35, 255, 255), mask);
  cv::Mat labels;
  cv::Mat stats;
  cv::Mat centroids;
  const int num = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);
  bool have_best = false;
  int best_x = 0;
  int best_y = 0;
  int best_area = 0;
  for (int i = 1; i < num; ++i) {
    const int bw = stats.at<int>(i, cv::CC_STAT_WIDTH);
    const int bh = stats.at<int>(i, cv::CC_STAT_HEIGHT);
    const int area = stats.at<int>(i, cv::CC_STAT_AREA);
    if (area < 800 || area > 8000) continue;
    if (!(bw >= 45 && bw <= 110 && bh >= 45 && bh <= 110)) continue;
    if (area > best_area) {
      best_area = area;
      best_x = static_cast<int>(std::nearbyint(centroids.at<double>(i, 0))) + x1;
      best_y = static_cast<int>(std::nearbyint(centroids.at<double>(i, 1))) + y1;
      have_best = true;
    }
  }
  if (!have_best) return std::nullopt;
  return std::make_pair(best_x, best_y);
}

bool RagnarokBot::handle_skill_menu(const cv::Mat& screen) {
  // จัดการเมนูสกิลตอนเควสบังคับอัปเกรดสกิล: กด + เพิ่มเลเวล -> กด ✓ ยืนยัน -> ทำซ้ำจนแต้มหมด -> ปิดเมนู
  if (!vision->exists(SKILL_MENU_TEMPLATE)) return false;
  // หน้าเควสใช้ไอคอนหัวมุมซ้ายบนคล้ายกัน (match ~0.88) — ต้องกันไม่ให้สกิลเมนู handler
  // ไปคิดว่าหน้าเควสคือเมนูสกิลแล้วกดลูกศรปิดหน้าเควสทิ้ง
  if (!vision->find(screen, SKILL_MENU_TEMPLATE, 0.93).has_value()) return false;
  if (vision->exists(SKILL_CONFIRM_TEMPLATE)) {
    auto m = vision->find(screen, SKILL_CONFIRM_TEMPLATE);
    if (m) {
      tap(*m);
      sleep_human(0.5, 0.9);
      return true;
    }
  }
  // ปุ่มยืนยัน/แนะนำสีเหลืองอาจถูกมือสอน/ป็อปอัปบัง -> หา จากสีเหลืองแทน
  auto pt = _find_skill_confirm_color(screen);
  if (pt) {
    log_info("เจอปุ่มแนะนำ/ยืนยันสกิลสีเหลือง (อาจถูกมือสอนบัง) -> กด");
    tap_at(pt->first, pt->second, "ปุ่มแนะนำ/ยืนยันสกิล");
    sleep_human(0.5, 0.9);
    return true;
  }
  if (vision->exists(SKILL_PLUS_TEMPLATE)) {
    // ระหว่างมือสอน บอทชี้ปุ่ม + อาจบังบางส่วน -> ยอมรับ threshold ต่ำลง
    auto m = vision->find(screen, SKILL_PLUS_TEMPLATE, 0.55);
    if (m) {
      tap(*m);
      sleep_human(0.5, 0.9);
      return true;
    }
  }
  // แท็บ T1: ถ้ามีปุ่ม + ค้างอยู่ (ยังมีแต้มให้อัป) ให้กด "อัปแต้มทั้งหมด" แล้วค่อยกด ✓ ในรอบถัดไป
  const bool t1_plus = vision->exists(SKILL_T1_PLUS_TEMPLATE) &&
                       vision->find(screen, SKILL_T1_PLUS_TEMPLATE).has_value();
  if (t1_plus && vision->exists(SKILL_APPLY_ALL_TEMPLATE)) {
    auto m = vision->find(screen, SKILL_APPLY_ALL_TEMPLATE);
    if (m) {
      log_info("กด 'อัปแต้มทั้งหมด' ในหน้า สกิล T1");
      tap(*m);
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  // ไม่มีปุ่ม + หรือ ✓ แล้ว (แต้มหมด/ไม่มีอะไรต้องอัป) -> กดลูกศรย้อนกลับปิดเมนู
  tap_at(SKILL_BACK_POINT[0], SKILL_BACK_POINT[1], "ปิดเมนูสกิล");
  return true;
}

bool RagnarokBot::_effect_confirm_is_enabled(const cv::Mat& screen, int cx, int cy) {
  // ปุ่มยืนยันในหน้าเลือกเอฟเฟกต์เป็นสีน้ำเงิน (เลือกการ์ดแล้ว) หรือสีเทา (ยังไม่ได้เลือก)
  const int h = screen.rows;
  const int w = screen.cols;
  const int x1 = std::max(0, cx - 100);
  const int x2 = std::min(w, cx + 100);
  const int y1 = std::max(0, cy - 26);
  const int y2 = std::min(h, cy + 26);
  if (x2 <= x1 || y2 <= y1) return false;
  cv::Mat roi = screen(cv::Rect(x1, y1, x2 - x1, y2 - y1));
  cv::Mat roi_f;
  roi.convertTo(roi_f, CV_32F);
  const cv::Scalar m = cv::mean(roi_f);
  const double b = m[0];
  const double r = m[2];
  // ปุ่มสีน้ำเงิน/ม่วงอมฟ้า: B สูงกว่า R ชัดเจน; ปุ่มสีเทา: B≈G≈R
  return (b - r) > 30.0;
}

bool RagnarokBot::handle_effect_select(const cv::Mat& screen) {
  // ป็อปอัป 'เลือก 1 เอฟเฟกต์':
  // - ปุ่มยืนยันเป็นสีน้ำเงิน (เลือกการ์ดแล้ว) -> กดยืนยัน
  // - ยังเป็นสีเทา/ยังไม่ได้เลือกการ์ด -> แตะการ์ดสกิลก่อน
  std::optional<std::pair<int, int>> center;
  // ตรวจว่าหน้าเลือกเอฟเฟกต์เปิดอยู่จากข้อความ "ยืนยัน"
  if (vision->exists(EFFECT_CONFIRM_LABEL_TEMPLATE)) {
    auto m = vision->find(screen, EFFECT_CONFIRM_LABEL_TEMPLATE);
    if (m) center = m->center();
  }
  if (!center) {
    if (auto m = find_any(screen, {EFFECT_CONFIRM_ENABLED_TEMPLATE, EFFECT_CONFIRM_DISABLED_TEMPLATE})) {
      center = m->center();
    }
  }
  if (!center) return false;
  const int cx = center->first;
  const int cy = center->second;
  if (_effect_confirm_is_enabled(screen, cx, cy)) {
    log_info("ยืนยันเอฟเฟกต์ที่เลือก");
    tap_at(cx, cy, "ปุ่มยืนยันเอฟเฟกต์");
    sleep_human(0.8, 1.4);
    return true;
  }
  log_info("หน้าเลือกเอฟเฟกต์ (ยังไม่ได้เลือกการ์ด) -> แตะการ์ดสกิลก่อน");
  tap_at(EFFECT_CARD_POINT[0], EFFECT_CARD_POINT[1], "เลือกการ์ดเอฟเฟกต์");
  sleep_human(0.8, 1.4);
  return true;
}

bool RagnarokBot::handle_stats_screen(const cv::Mat& screen) {
  // หน้าจออัปแต้มคุณสมบัติ: ติ๊ก 'อัปแต้มอัตโนมัติ' -> ยืนยัน -> ปิดหน้าจอ
  if (!vision->exists(STATS_SCREEN_TEMPLATE) ||
      !vision->find(screen, STATS_SCREEN_TEMPLATE).has_value()) {
    _stats_clicks = 0;
    return false;
  }
  if (vision->exists(STATS_CHECKBOX_OFF_TEMPLATE)) {
    auto m = vision->find(screen, STATS_CHECKBOX_OFF_TEMPLATE);
    if (m) {
      log_info("ติ๊ก 'อัปแต้มอัตโนมัติ'");
      tap(*m);
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  // ถ้ายังไม่ได้ติ๊กออโต้ (เช่นมีแต้มค้าง) ให้กดปุ่มอัปแต้มทั้งหมดสุดขอบหน้าจอไม่เกิน 2 ครั้งต่อการเปิดหน้าจอ
  if (_stats_clicks < 2 && vision->exists(STATS_APPLY_TEMPLATE)) {
    auto m = vision->find(screen, STATS_APPLY_TEMPLATE);
    if (m) {
      _stats_clicks += 1;
      log_info("กด 'อัปแต้มทั้งหมด'");
      tap(*m);
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  tap_at(STATS_BACK_POINT[0], STATS_BACK_POINT[1], "ปิดหน้าจอ Stats");
  _stats_clicks = 0;
  return true;
}

bool RagnarokBot::handle_jigsaw(const cv::Mat& screen) {
  // เกมจิ๊กซอว์ (หน้าหนังสือ 'เกมจิ๊กซอว์'): ลากสลับช่อง 1<->9 แล้ว 2<->8 ตามลำดับ แล้วปิดหนังสือถ้ายังเปิดอยู่
  if (!_find(screen, JIGSAW_TITLE_TEMPLATE) && !_find(screen, JIGSAW_TITLE_LEFT_TEMPLATE)) {
    _jigsaw_step = 0;
    return false;
  }
  if (_jigsaw_step < static_cast<int>(JIGSAW_SWAPS.size())) {
    const auto& swap = JIGSAW_SWAPS[static_cast<size_t>(_jigsaw_step)];
    const int x1 = swap.from[0];
    const int y1 = swap.from[1];
    const int x2 = swap.to[0];
    const int y2 = swap.to[1];
    const char* label = _jigsaw_step == 0 ? "1<->9" : "2<->8";
    _jigsaw_step += 1;
    if (!_can_act_on_game()) {
      _jigsaw_step -= 1;
      return true;
    }
    log_info(fmt("เกมจิ๊กซอว์: ลากสลับช่อง %s (%d,%d) -> (%d,%d)", label, x1, y1, x2, y2));
    device->swipe(x1, y1, x2, y2, JIGSAW_SWIPE_MS);
    sleep_human(0.6, 1.0);
    return true;
  }
  log_info("เกมจิ๊กซอว์: ปิดหน้าหนังสือ");
  tap_at(JIGSAW_CLOSE_POINT[0], JIGSAW_CLOSE_POINT[1], "ปิดเกมจิ๊กซอว์");
  _jigsaw_step = 0;
  sleep_human(0.8, 1.4);
  return true;
}

}  // namespace hail_hydra
