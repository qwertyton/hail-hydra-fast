// Port of quest tracker / quest guide HUD/tracking helpers and handlers
// from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"
#include "core/imgio.h"
#include "core/time_util.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>

namespace hail_hydra {

using bot_detail::fmt;

namespace {

void mask_color_range(const cv::Mat& hsv, int h_lo, int h_hi, int s_lo, int v_lo, cv::Mat& out) {
  std::vector<cv::Mat> ch;
  cv::split(hsv, ch);
  out.create(hsv.rows, hsv.cols, CV_32FC1);
  for (int yy = 0; yy < hsv.rows; ++yy) {
    const uchar* hh = ch[0].ptr<uchar>(yy);
    const uchar* ss = ch[1].ptr<uchar>(yy);
    const uchar* vv = ch[2].ptr<uchar>(yy);
    float* dst = out.ptr<float>(yy);
    for (int xx = 0; xx < hsv.cols; ++xx) {
      const bool on = hh[xx] >= h_lo && hh[xx] <= h_hi && ss[xx] >= s_lo && vv[xx] >= v_lo;
      dst[xx] = on ? 255.0f : 0.0f;
    }
  }
}

void nan_to_zero(cv::Mat& m) {
  for (int yy = 0; yy < m.rows; ++yy) {
    float* p = m.ptr<float>(yy);
    for (int xx = 0; xx < m.cols; ++xx) {
      if (!std::isfinite(p[xx])) p[xx] = 0.0f;
    }
  }
}

}  // namespace

bool RagnarokBot::has_quest_tracker(const cv::Mat& screen) {
  // ตอนนี้มีแผงเควส (รายการเป้าหมาย) อยู่บนจอหรือไม่
  if (!vision->exists(QUEST_TRACKER_TEMPLATE)) return false;
  return vision->find(screen, QUEST_TRACKER_TEMPLATE).has_value();
}

bool RagnarokBot::in_trial_dungeon(const cv::Mat& screen) {
  // อยู่ใน Trial Dungeon (Dungeon บททดสอบสาย — มีแถบเวฟ/หัวข้อ Dungeon) หรือไม่
  return find_any(screen, TRIAL_DUNGEON_TEMPLATES).has_value();
}

bool RagnarokBot::_find_purple_hud_label(const cv::Mat& screen, const std::string& name,
                                         double threshold) {
  // หาแท็กสีม่วงบนแผงเควสหน้าเกม (เช่น [ไกด์] / [แนวทางการเล่น]) ด้วยการ match บนมาสก์สีม่วง
  auto it = _purple_tpl_cache.find(name);
  if (it == _purple_tpl_cache.end()) {
    std::optional<cv::Mat> cached;
    const auto path = vision->resolve(name);
    std::optional<cv::Mat> raw;
    if (path) raw = imread_unicode(*path, cv::IMREAD_UNCHANGED);
    if (!raw || raw->empty() || raw->channels() < 4) {
      cached = std::nullopt;
    } else {
      cv::Mat alpha;
      cv::extractChannel(*raw, alpha, 3);
      cv::Mat tpl;
      cv::threshold(alpha, tpl, 127, 255, cv::THRESH_BINARY);
      tpl.convertTo(tpl, CV_32F);
      cached = tpl;
    }
    it = _purple_tpl_cache.emplace(name, std::move(cached)).first;
  }
  if (!it->second || it->second->empty()) return false;
  const cv::Mat& tpl = *it->second;
  const int h = screen.rows;
  const int w = screen.cols;
  const int x1 = 65;
  const int y1 = 120;
  const int x2 = 390;
  const int y2 = std::min(h, 650);
  if (x2 <= x1 || y2 <= y1) return false;
  // numpy slicing clamps to the image bounds.
  const int cx2 = std::min(x2, w);
  const int cy1 = std::max(0, y1);
  const int cy2 = std::min(y2, h);
  if (cx2 <= x1 || cy2 <= cy1) return false;
  cv::Mat crop = screen(cv::Rect(x1, cy1, cx2 - x1, cy2 - cy1));
  cv::Mat hsv;
  cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
  cv::Mat smask;
  mask_color_range(hsv, 135, 168, 55, 40, smask);
  if (smask.rows < tpl.rows || smask.cols < tpl.cols) return false;
  cv::Mat res;
  cv::matchTemplate(smask, tpl, res, cv::TM_CCORR_NORMED);
  nan_to_zero(res);
  double max_val = 0.0;
  cv::minMaxLoc(res, nullptr, &max_val, nullptr, nullptr);
  return max_val >= threshold;
}

bool RagnarokBot::handle_quest_guide_hud(const cv::Mat& screen) {
  // เห็นเควส [ไกด์] หรือ [แนวทางการเล่น] บนแผงเควสหน้าเกม -> เปิดหน้าเควสเพื่อเข้าไปปิดการติดตาม
  if (_find(screen, QUEST_PAGE_TITLE_TEMPLATE)) return false;
  if (now_sec() < _quest_hud_guard_until) return false;
  const bool guide_hit = _find_purple_hud_label(screen, QUEST_HUD_GUIDE_LABEL_TEMPLATE);
  const bool howto_hit =
      guide_hit ? false : _find_purple_hud_label(screen, QUEST_HUD_HOWTO_LABEL_TEMPLATE);
  if (!guide_hit && !howto_hit) return false;
  const char* found = howto_hit ? "แนวทางการเล่น" : "ไกด์";
  log_info(fmt("เห็นเควส [%s] บนแผงเควส -> เปิดหน้าเควสเพื่อไปปิดการติดตาม", found));
  tap_at(QUEST_OPEN_BTN_POINT[0], QUEST_OPEN_BTN_POINT[1], "เปิดหน้าเควส");
  _quest_hud_guard_until = now_sec() + 8.0;
  sleep_human(0.8, 1.4);
  return true;
}

std::optional<Match> RagnarokBot::_quest_detail_eye(const cv::Mat& screen) {
  // ไอคอนตาเขียวที่มุมขวาบนของแผงรายละเอียดในหน้าเควส (ไอคอนปิดการติดตามของเควสที่เลือกอยู่)
  const int h = screen.rows;
  const int w = screen.cols;
  const int dx1 = 1420;
  const int dy1 = 100;
  const int dx2 = std::min(w, 1570);
  const int dy2 = std::min(h, 230);
  if (dx2 <= dx1 || dy2 <= dy1 || !vision->exists(QUEST_TRACK_ON_TEMPLATE)) return std::nullopt;
  const auto eyes = vision->find_all(screen, QUEST_TRACK_ON_TEMPLATE, std::nullopt,
                                     BotRegion{dx1, dy1, dx2, dy2});
  if (eyes.empty()) return std::nullopt;
  const Match* best = &eyes[0];
  for (const auto& m : eyes) {
    if (m.center().first < best->center().first) best = &m;
  }
  return *best;
}

std::optional<cv::Mat> RagnarokBot::_quest_list_fp(const cv::Mat& screen) {
  // ภาพย่อส่วนรายการเควส (ใช้เทียบว่าสไวป์เลื่อนรายการแล้วหรือยัง/สุดหรือยัง)
  const int h = screen.rows;
  const int y1 = 95;
  const int y2 = std::min(h, 890);
  const int x1 = 260;
  const int x2 = 715;
  if (y2 <= y1 || screen.cols <= x1) return std::nullopt;
  const int cx2 = std::min(x2, screen.cols);
  if (cx2 <= x1) return std::nullopt;
  cv::Mat roi = screen(cv::Rect(x1, y1, cx2 - x1, y2 - y1));
  if (roi.empty()) return std::nullopt;
  cv::Mat gray;
  if (roi.channels() == 3) {
    cv::cvtColor(roi, gray, cv::COLOR_BGR2GRAY);
  } else {
    gray = roi;
  }
  cv::Mat out;
  cv::resize(gray, out, cv::Size(32, 24), 0.0, 0.0, cv::INTER_AREA);
  return out;
}

void RagnarokBot::_scroll_guide_list_to_top() {
  // เลื่อนรายการแท็บไกด์กลับขึ้นด้านบน (หลังไล่ปิดครบแล้ว)
  if (!_can_act_on_game()) return;
  const int swipes = std::max(1, std::min(_quest_guide_scrolls, 12));
  for (int i = 0; i < swipes; ++i) {
    device->swipe(480, 300, 480, 760, 280);
    sleep_plain(0.12);
  }
  _quest_guide_scrolls = 0;
}

std::optional<Match> RagnarokBot::_find_green_label(const cv::Mat& screen, const std::string& name,
                                                    const std::array<int, 4>& region,
                                                    double threshold) {
  // หาแท็กตัวอักษรสีเขียว (เช่น [งานมอบหมาย]) ด้วยการ match บนมาสก์สีเขียว
  auto it = _green_tpl_cache.find(name);
  if (it == _green_tpl_cache.end()) {
    std::optional<cv::Mat> cached;
    const auto path = vision->resolve(name);
    std::optional<cv::Mat> raw;
    if (path) raw = imread_unicode(*path, cv::IMREAD_COLOR);
    if (!raw || raw->empty()) {
      cached = std::nullopt;
    } else {
      cv::Mat hsv;
      cv::cvtColor(*raw, hsv, cv::COLOR_BGR2HSV);
      cv::Mat mask;
      mask_color_range(hsv, 45, 80, 60, 80, mask);
      if (cv::sum(mask)[0] > 0.0) {
        cached = mask;
      } else {
        cached = std::nullopt;
      }
    }
    it = _green_tpl_cache.emplace(name, std::move(cached)).first;
  }
  if (!it->second || it->second->empty()) return std::nullopt;
  const cv::Mat& tpl = *it->second;
  int x1 = region[0];
  int y1 = region[1];
  int x2 = region[2];
  int y2 = region[3];
  const int h = screen.rows;
  const int w = screen.cols;
  x1 = std::max(0, x1);
  y1 = std::max(0, y1);
  x2 = std::min(w, x2);
  y2 = std::min(h, y2);
  if (x2 <= x1 || y2 <= y1) return std::nullopt;
  cv::Mat crop = screen(cv::Rect(x1, y1, x2 - x1, y2 - y1));
  cv::Mat hsv;
  cv::cvtColor(crop, hsv, cv::COLOR_BGR2HSV);
  cv::Mat smask;
  mask_color_range(hsv, 45, 80, 60, 80, smask);
  if (smask.rows < tpl.rows || smask.cols < tpl.cols) return std::nullopt;
  cv::Mat res;
  cv::matchTemplate(smask, tpl, res, cv::TM_CCORR_NORMED);
  nan_to_zero(res);
  double max_val = 0.0;
  cv::Point max_loc;
  cv::minMaxLoc(res, nullptr, &max_val, nullptr, &max_loc);
  if (max_val < threshold) return std::nullopt;
  Match m;
  m.name = name;
  m.score = max_val;
  m.x = x1 + max_loc.x;
  m.y = y1 + max_loc.y;
  m.w = tpl.cols;
  m.h = tpl.rows;
  return m;
}

bool RagnarokBot::handle_quest_guide_tracking(const cv::Mat& screen) {
  // หน้าเควส: ปิดการติดตามเควสแนวทางเล่น/ไกด์ (แท็บการเดินทางปิดเฉพาะแถว "ทางการเล่น")
  if (!_find(screen, QUEST_PAGE_TITLE_TEMPLATE)) {
    _quest_travel_checked = false;
    _quest_guide_checked = false;
    _quest_pending_detail = false;
    _quest_eye_clicks = 0;
    _quest_detail_misses = 0;
    _quest_guard_until = 0.0;
    _quest_tab_switch_attempts = 0;
    _quest_guide_scrolls = 0;
    _quest_scroll_pending = false;
    _quest_scroll_fp.reset();
    _quest_assigned_checked = false;
    return false;
  }
  const double now = now_sec();
  if (now < _quest_guard_until) return true;
  if (!vision->exists(QUEST_TRACK_ON_TEMPLATE)) return false;
  if (_quest_scroll_pending) {
    _quest_scroll_pending = false;
    const auto cur_fp = _quest_list_fp(screen);
    const auto old_fp = _quest_scroll_fp;
    _quest_scroll_fp.reset();
    bool same = false;
    if (cur_fp && old_fp && cur_fp->rows == old_fp->rows && cur_fp->cols == old_fp->cols) {
      cv::Mat a;
      cv::Mat b;
      cur_fp->convertTo(a, CV_32F);
      old_fp->convertTo(b, CV_32F);
      cv::Mat diff;
      cv::absdiff(a, b, diff);
      const double diff_mean = cv::mean(diff)[0];
      same = diff_mean < 3.0;
    }
    if (same) {
      log_info("แท็บไกด์: เลื่อนรายการสุดแล้ว -> กลับขึ้นด้านบน");
      _scroll_guide_list_to_top();
      _quest_guide_checked = true;
      _quest_guard_until = now_sec() + 0.8;
      return true;
    }
  }
  const int h = screen.rows;
  const int w = screen.cols;
  const bool travel_active = _find(screen, QUEST_TRAVEL_TAB_ACTIVE_TEMPLATE).has_value();
  // สแตมป์ quest_guide_tab_active.json ตั้ง 0.92 แต่ภาพจริงแท็บไกด์ตอน aktif ได้ ~0.91
  // (ตอนไม่ aktif ราว 0.86) -> ใช้ 0.88 เพื่อไม่ให้พลาดแท็บไกด์และไม่ไปโดนแท็บอื่น
  const bool guide_active =
      vision->exists(QUEST_GUIDE_TAB_ACTIVE_TEMPLATE) &&
      vision->find(screen, QUEST_GUIDE_TAB_ACTIVE_TEMPLATE, 0.88).has_value();
  if (!travel_active && !guide_active) {
    // อยู่แท็บอื่น/กำลังเปลี่ยนแท็บ -> ไปแท็บการเดินทางก่อน (จำกัดจำนวนครั้งกันวน)
    if (_quest_tab_switch_attempts >= 3) return false;
    _quest_tab_switch_attempts += 1;
    _quest_pending_detail = false;
    _quest_detail_misses = 0;
    tap_at(QUEST_TRAVEL_TAB_POINT[0], QUEST_TRAVEL_TAB_POINT[1], "เปิดแท็บการเดินทาง");
    _quest_guard_until = now_sec() + 1.0;
    sleep_human(0.8, 1.4);
    return true;
  }
  if (_quest_pending_detail) {
    auto eye = _quest_detail_eye(screen);
    if (eye) {
      if (_quest_eye_clicks >= 40) return false;
      _quest_eye_clicks += 1;
      _quest_detail_misses = 0;
      _quest_pending_detail = false;
      log_info(fmt("กดปิดการติดตามที่ไอคอนตาแผงรายละเอียด (ครั้งที่ %d)", _quest_eye_clicks));
      tap(*eye);
      _quest_guard_until = now_sec() + 1.8;
      sleep_human(0.8, 1.4);
      return true;
    }
    // แผงรายละเอียดยังไม่เปลี่ยนเป็นตาเขียว (อนิเมชัน/โหลด) -> รอสั้น ๆ ก่อน ไม่สลับแท็บระหว่างนี้
    _quest_detail_misses += 1;
    if (_quest_detail_misses >= 8) {
      _quest_pending_detail = false;
      _quest_detail_misses = 0;
    }
    _quest_guard_until = now_sec() + 0.4;
    return true;
  }
  if (!_quest_assigned_checked) {
    if (travel_active) {
      // แท็บ "การเดินทาง": ถ้ามีแท็ก [งานมอบหมาย] ในรายการ ให้คลิกเลือกแถวนั้นก่อนเป็นอันดับแรก
      _quest_assigned_checked = true;
      auto assigned = _find_green_label(
          screen, QUEST_BOARD_ASSIGNED_LABEL_TEMPLATE, std::array<int, 4>{250, 90, 800, std::min(h, 890)});
      if (assigned) {
        log_info("เจอ [งานมอบหมาย] ในแท็บเควส -> คลิกเลือกงานมอบหมายก่อน");
        tap(*assigned);
        _quest_guard_until = now_sec() + 1.2;
        sleep_human(0.8, 1.4);
        return true;
      }
    } else if (guide_active) {
      // เปิดหน้าเควสมาแท็บไกด์ -> ไปแท็บการเดินทางก่อนเพื่อเช็ค [งานมอบหมาย]
      _quest_pending_detail = false;
      _quest_detail_misses = 0;
      tap_at(QUEST_TRAVEL_TAB_POINT[0], QUEST_TRAVEL_TAB_POINT[1], "เปิดแท็บการเดินทาง");
      _quest_guard_until = now_sec() + 1.0;
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  if (travel_active) {
    auto label = _find(screen, QUEST_HOWTO_LABEL_TEMPLATE);
    // (แท็บการเดินทาง) ไม่เลื่อนหา: ปิดเฉพาะแถว "ทางการเล่น" ที่มองเห็น
    // ไม่แตะเควสอื่นในแท็บการเดินทาง เช่น [Class]... หรือ "เดินทาง]..."
    if (label) {
      const int x1 = std::max(0, label->x + label->w - 12);
      const int y1 = std::max(0, label->y - 24);
      const int x2 = std::min(w, label->x + label->w + 220);
      const int y2 = std::min(h, label->y + label->h + 24);
      std::vector<Match> row_eyes;
      if (x2 > x1 && y2 > y1) {
        row_eyes = vision->find_all(screen, QUEST_TRACK_ON_TEMPLATE, std::nullopt,
                                    BotRegion{x1, y1, x2, y2});
      }
      if (!row_eyes.empty()) {
        log_info(
            "เจอเควส 'ทางการเล่น' ที่ยังเปิดติดตาม (ตาเขียว) -> เลือกแถวเพื่อปิดที่แผงรายละเอียด");
        tap(*label);
        _quest_pending_detail = true;
        _quest_guard_until = now_sec() + 1.0;
        sleep_human(0.8, 1.4);
        return true;
      }
    }
    _quest_travel_checked = true;
    if (!_quest_guide_checked) {
      log_info("หน้าเควส: ไปแท็บ 'ไกด์' เพื่อปิดเควส [ไกด์] (เลื่อนดูได้ถ้ามีหลายรายการ)");
      _quest_pending_detail = false;
      _quest_detail_misses = 0;
      _quest_guide_scrolls = 0;
      _quest_scroll_pending = false;
      _quest_scroll_fp.reset();
      tap_at(QUEST_GUIDE_TAB_POINT[0], QUEST_GUIDE_TAB_POINT[1], "เปิดแท็บไกด์");
      _quest_guard_until = now_sec() + 1.2;
      sleep_human(0.8, 1.4);
      return true;
    }
    _quest_hud_guard_until = now_sec() + 20.0;
    return false;
  }
  // guide_active: หาไอคอนตาเขียวทุกแถวที่มองเห็นในลิสต์แท็บไกด์
  const auto eyes =
      vision->find_all(screen, QUEST_TRACK_ON_TEMPLATE, std::nullopt, BotRegion{250, 90, 760, h});
  if (!eyes.empty()) {
    const Match* best = &eyes[0];
    for (const auto& m : eyes) {
      const auto c = m.center();
      const auto bc = best->center();
      if (c.second < bc.second || (c.second == bc.second && c.first < bc.first)) best = &m;
    }
    const int ey = best->center().second;
    log_info(fmt("เจอเควส [ไกด์] ที่ยังเปิดติดตาม (ตาเขียว) ที่ y=%d -> เลือกแถวเพื่อปิดที่แผงรายละเอียด",
                 ey));
    tap_at(430, ey, "เลือกแถวเควส [ไกด์]");
    _quest_pending_detail = true;
    _quest_guard_until = now_sec() + 1.0;
    sleep_human(0.8, 1.4);
    return true;
  }
  if (!_quest_guide_checked) {
    if (_quest_guide_scrolls < 8) {
      _quest_guide_scrolls += 1;
      _quest_scroll_fp = _quest_list_fp(screen);
      _quest_scroll_pending = true;
      log_info(fmt("แท็บไกด์: เลื่อนดูรายการถัดไป (ครั้งที่ %d)", _quest_guide_scrolls));
      if (_can_act_on_game()) {
        device->swipe(480, 770, 480, 300, 350);
      }
      _quest_guard_until = now_sec() + 1.2;
      sleep_human(0.8, 1.4);
      return true;
    }
    _quest_guide_checked = true;
    _scroll_guide_list_to_top();
  }
  if (!_quest_travel_checked) {
    log_info("หน้าเควส: ไปแท็บ 'การเดินทาง' เพื่อเช็คเควส 'แนวทางการเล่น'");
    _quest_pending_detail = false;
    _quest_detail_misses = 0;
    tap_at(QUEST_TRAVEL_TAB_POINT[0], QUEST_TRAVEL_TAB_POINT[1], "เปิดแท็บการเดินทาง");
    _quest_guard_until = now_sec() + 1.2;
    sleep_human(0.8, 1.4);
    return true;
  }
  _quest_hud_guard_until = now_sec() + 20.0;
  return false;
}

}  // namespace hail_hydra
