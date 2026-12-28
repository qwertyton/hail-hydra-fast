// Port of RagnarokBot helper/action methods from bot/automation.py
// (grab, foreground guards, tap/click/find_any, sleep_human, request_stop).

#include "bot/engine.h"

#include "core/time_util.h"
#include "device/device_error.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <exception>

namespace hail_hydra {

using bot_detail::fmt;

// ---------- persistent state (defined in engine.cpp too? keep single definition there) ----------

cv::Mat RagnarokBot::grab() {
  cv::Mat screen = device->screenshot();
  if (preview_callback) {
    try {
      preview_callback(screen);
    } catch (...) {
    }
  }
  if (vision) vision->begin_frame(screen);
  return screen;
}

void RagnarokBot::invalidate_foreground_cache() {
  _fg_cache_value.reset();
  _fg_cache_until = 0.0;
}

std::string RagnarokBot::foreground_package() {
  // Phase 6 optional cache (TTL cfg.foreground_cache_ms; default 0 = off).
  const double now = now_sec();
  if (cfg.foreground_cache_ms > 0 && _fg_cache_value.has_value() && now < _fg_cache_until) {
    return *_fg_cache_value;
  }
  // Python: try device.foreground_package() except Exception -> debug log, "".
  std::string result;
  try {
    result = device->foreground_package();
  } catch (const std::exception& e) {
    log.debug(kLogName, fmt("อ่าน foreground package ไม่ได้: %s", e.what()));
    result.clear();
  } catch (...) {
    result.clear();
  }
  if (cfg.foreground_cache_ms > 0) {
    _fg_cache_value = result;
    _fg_cache_until = now_sec() + static_cast<double>(cfg.foreground_cache_ms) / 1000.0;
  }
  return result;
}

bool RagnarokBot::game_in_foreground() { return foreground_package() == cfg.package; }

void RagnarokBot::_handle_not_game_foreground(const std::string& pkg) {
  // เกมไม่อยู่หน้าจอ -> เปิดเกมแล้วรอ (ไม่แตะหน้าจอเด็ดขาด กันไปคลิกแอปอื่น)
  const double now = now_sec();
  const std::string key = pkg.empty() ? "(ไม่ทราบ)" : pkg;
  if (!_fg_warn_key.has_value() || *_fg_warn_key != key) {
    _fg_warn_key = key;
    log.warning(kLogName,
                fmt("เกม %s ยังไม่ได้อยู่หน้าจอ (ตอนนี้: %s) -> เปิดเกมแล้วรอจนขึ้นหน้าเกม "
                    "(จะไม่คลิกหน้าจอ/แอปอื่น)",
                    cfg.package.c_str(), key.c_str()));
  }
  if (now >= _fg_launch_after) {
    _fg_launch_after = now + 3.0;
    try {
      device->start_app();
      invalidate_foreground_cache();
      log_info(fmt("สั่งเปิดเกม %s แล้ว รอจนเกมขึ้นหน้าจอ ...", cfg.package.c_str()));
    } catch (const DeviceError& e) {
      log_warning(fmt("สั่งเปิดเกมไม่สำเร็จ: %s (จะลองใหม่)", e.what()));
    }
  }
  sleep_plain(0.5);
}

bool RagnarokBot::ensure_game_foreground() {
  // เช็คว่าเกมอยู่หน้าจอจริงไหม; ถ้าไม่ใช่ (ยังไม่เปิด/หลุดไปแอปอื่น) ให้เปิดเกมแล้วรอ
  const std::string pkg = foreground_package();
  if (pkg == cfg.package) {
    _fg_warn_key.reset();
    _fg_launch_after = 0.0;
    return true;
  }
  _handle_not_game_foreground(pkg);
  return false;
}

bool RagnarokBot::_can_act_on_game() {
  // กันคลิกผิดแอป: ต้องแน่ใจว่าเกมอยู่หน้าจอก่อนทุกครั้งที่จะแตะ/ปัด/พิมพ์
  const std::string pkg = foreground_package();
  if (pkg == cfg.package) return true;
  _handle_not_game_foreground(pkg);
  return false;
}

bool RagnarokBot::_clear_text() {
  if (!_can_act_on_game()) return false;
  device->clear_text();
  return true;
}

bool RagnarokBot::_input_text(const std::string& text) {
  if (!_can_act_on_game()) return false;
  device->input_text(text);
  return true;
}

void RagnarokBot::sleep_plain(double seconds) {
  if (sleep_plain_override) {
    sleep_plain_override(seconds);
    return;
  }
  sleep_seconds(seconds);
}

void RagnarokBot::sleep_human(std::optional<double> lo, std::optional<double> hi) {
  // หน่วงแบบสุ่มให้จังหวะดูเป็นธรรมชาติ (คูณด้วย sleep_scale ใน config — ยิ่งน้อยยิ่งเร็ว)
  if (sleep_human_override) {
    sleep_human_override();
    return;
  }
  const double scale = std::max(0.05, cfg.sleep_scale);
  const double lo_v = (lo ? *lo : cfg.delay_min) * scale;
  const double hi_v = (hi ? *hi : cfg.delay_max) * scale;
  if (hi_v <= 0 && lo_v <= 0) return;
  const double total = std::max(0.0, rand_uniform(std::min(lo_v, hi_v), std::max(lo_v, hi_v)));
  const double deadline = now_sec() + total;
  // นอนเป็นช่วงสั้นๆ เพื่อให้ request_stop() (ปุ่มหยุดใน GUI) หยุดได้ภายใน ~0.1 วินาที
  while (!_stop_requested.load()) {
    const double remaining = deadline - now_sec();
    if (remaining <= 0) return;
    sleep_plain(std::min(0.1, remaining));
  }
}

void RagnarokBot::request_stop() {
  // ขอให้บอทหยุดจากภายนอก (ปุ่มหยุดใน GUI) — ลูปจะจบภายในไม่กี่วินาที
  _stop_requested.store(true);
  running.store(false);
}

void RagnarokBot::tap(const Match& match) {
  if (!_can_act_on_game()) return;
  // ถ้า template กำหนด click_offset ไว้ (จุดที่มือชี้/ปุ่มจริง) ให้คลิกตรงนั้น ไม่งั้นคลิกกลาง template
  std::optional<std::pair<int, int>> offset;
  if (vision->exists(match.name)) offset = vision->click_offset(match.name);
  int x = 0;
  int y = 0;
  if (offset) {
    x = match.x + offset->first;
    y = match.y + offset->second;
  } else {
    const auto c = match.center();
    x = c.first;
    y = c.second;
  }
  log_info(fmt("แตะ %s ที่ (%d, %d) คะแนน %.2f", match.name.c_str(), x, y, match.score));
  device->tap(x, y);
  sleep_human();
}

void RagnarokBot::tap_at(int x, int y, const std::string& label) {
  // แตะพิกัดตรง ๆ (สุ่มขยับเล็กน้อย) + หน่วงแบบมนุษย์
  if (!_can_act_on_game()) return;
  x += rand_int(-4, 4);
  y += rand_int(-3, 3);
  log_info(fmt("แตะ %s ที่ (%d, %d)", label.empty() ? "จุดคงที่" : label.c_str(), x, y));
  device->tap(x, y);
  sleep_human();
}

std::optional<Match> RagnarokBot::click(const std::string& name, std::optional<cv::Mat> screen,
                                        double timeout, std::optional<double> threshold,
                                        std::optional<BotRegion> region) {
  // หา template 'name' แล้วคลิก; ถ้า timeout > 0 จะรอจนเจอ (ไม่เจอคืน None)
  std::optional<Match> m;
  if (timeout > 0) {
    auto res = vision->wait_for([this]() { return grab(); }, name, timeout, 0.5, threshold, region);
    m = res.first;
  } else {
    cv::Mat sc;
    if (screen) {
      sc = *screen;
    } else {
      sc = grab();
    }
    m = vision->find(sc, name, threshold, region);
  }
  if (m) tap(*m);
  return m;
}

std::optional<Match> RagnarokBot::find_any(const cv::Mat& screen,
                                           const std::vector<std::string>& names,
                                           std::optional<BotRegion> region) {
  return vision->find_any(screen, names, region);
}

std::optional<Match> RagnarokBot::_find(const cv::Mat& screen, const std::string& name) {
  if (!vision->exists(name)) return std::nullopt;
  return vision->find(screen, name);
}

bool RagnarokBot::_is_landscape(const cv::Mat& screen) {
  // ภาพแคปเป็นแนวนอนหรือไม่ (template/พิกัดทั้งหมดอิงจอแนวนอน 1600x900)
  const int h = screen.rows;
  const int w = screen.cols;
  return w >= h;
}

cv::Mat RagnarokBot::_fingerprint(const cv::Mat& screen) {
  // ภาพย่อขนาดเล็กสำหรับเทียบว่าหน้าจอเปลี่ยนไปจากเดิมหรือยัง
  cv::Mat small;
  cv::resize(screen, small, cv::Size(32, 18), 0.0, 0.0, cv::INTER_AREA);
  cv::Mat gray;
  if (small.channels() == 3) {
    cv::cvtColor(small, gray, cv::COLOR_BGR2GRAY);
  } else {
    gray = small;
  }
  cv::Mat out;
  gray.convertTo(out, CV_32F);
  return out;
}

int RagnarokBot::rand_int(int a, int b) {
  std::uniform_int_distribution<int> dist(a, b);
  return dist(rng_);
}

double RagnarokBot::rand_uniform(double a, double b) {
  std::uniform_real_distribution<double> dist(a, b);
  return dist(rng_);
}

}  // namespace hail_hydra
