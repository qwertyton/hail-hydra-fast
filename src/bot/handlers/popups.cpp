// Port of popup/item-quantity/auto-battle handlers from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"
#include "core/time_util.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace hail_hydra {

using bot_detail::fmt;

std::optional<Match> RagnarokBot::handle_item_quantity(const cv::Mat& screen) {
  // ป็อปอัป 'เลือกจำนวน' ของไอเทม: กด MAX ก่อน -> รอบถัดไปกดยืนยัน (ต้องมาก่อนปุ่ม 'ใช้' ที่อยู่ด้านหลัง)
  auto ok = _find(screen, ITEM_QUANTITY_CONFIRM_TEMPLATE);
  if (!ok) {
    _item_qty_maxed = false;
    return std::nullopt;
  }
  if (now_sec() < _item_qty_guard_until) {
    // เพิ่งกดยืนยันไป ป็อปอัปอาจยังปิดไม่เสร็จ -> ห้ามคลิกซ้ำ/คลิกทะลุไปปุ่มด้านหลัง
    return ok;
  }
  if (!_item_qty_maxed) {
    auto mx = _find(screen, ITEM_QUANTITY_MAX_TEMPLATE);
    if (mx) {
      log_info("ป็อปอัปเลือกจำนวนไอเทม -> กด MAX");
      tap(*mx);
      _item_qty_maxed = true;
      sleep_human(0.5, 0.9);
      return mx;
    }
  }
  log_info("ป็อปอัปเลือกจำนวนไอเทม -> กดยืนยัน");
  tap(*ok);
  _item_qty_maxed = false;
  _item_qty_guard_until = now_sec() + 1.8;
  sleep_human(0.8, 1.4);
  return ok;
}

void RagnarokBot::_reset_popup_repeat() {
  _popup_repeat_name.reset();
  _popup_repeat_pos.reset();
  _popup_repeat_count = 0;
  _popup_repeat_warned = false;
}

bool RagnarokBot::_same_popup_spot(const std::string& name, const Match& m) {
  if (!_popup_repeat_name.has_value() || *_popup_repeat_name != name ||
      !_popup_repeat_pos.has_value()) {
    return false;
  }
  const int px = _popup_repeat_pos->first;
  const int py = _popup_repeat_pos->second;
  return std::abs(m.x - px) <= POPUP_REPEAT_RADIUS && std::abs(m.y - py) <= POPUP_REPEAT_RADIUS;
}

std::optional<Match> RagnarokBot::handle_popups(std::optional<cv::Mat> screen,
                                               std::vector<std::string> extra, bool quick) {
  // ถ้าเจอ template ที่ต้องคลิก (เช่น แตะเพื่อข้าม/ป็อปอัป) ให้คลิกแล้วคืน Match (ไม่เจอคืน None)
  // quick=True = เช็คเฉพาะปุ่มข้าม/ป็อปอัปที่พบบ่อย (ข้ามกลุ่มรูปมือสอนที่ค่อนข้างช้า) ใช้ในลูป burst
  cv::Mat sc;
  if (screen) {
    sc = *screen;
  } else {
    sc = grab();
  }
  // ป็อปอัป "เลือกจำนวน" (MAX -> ยืนยัน) ต้องจัดการก่อนปุ่ม "ใช้" ด้านหลัง
  auto m_qty = handle_item_quantity(sc);
  if (m_qty) return m_qty;

  // Brave Trials: ปุ่มซ้ายเป็น "ยกเลิก" = กำลังทำงานอยู่ ห้ามกด
  // แต่ถ้าปุ่มกลับมาเป็น "ดำเนินการ" อีกครั้ง (เช่น รอบ/wave ถัดไป) ต้องกดได้ใหม่
  const double now = now_sec();
  const bool cancel_visible = _find(sc, BRAVE_CANCEL_LABEL_TEMPLATE).has_value();
  if (cancel_visible) {
    _brave_proceed_pressed = true;
    _brave_cancel_state_seen = true;
  } else {
    if (_brave_cancel_state_seen) {
      // ปุ่มซ้ายถูก reset กลับจาก "ยกเลิก" (เช่น เปลี่ยนด่าน/จบรอบ) -> ต้องเช็ค/กดใหม่ทันที
      _brave_proceed_pressed = false;
      _brave_proceed_guard_until = 0.0;
      _brave_cancel_state_seen = false;
      log_info("ปุ่มซ้าย Brave Trials รีเซ็ตกลับสู่ปกติ (เช่น เปลี่ยนด่าน) -> ตรวจปุ่มใหม่ทันที");
    } else if (now >= _brave_proceed_guard_until) {
      _brave_proceed_pressed = false;
    }
  }
  const bool blocked_proceed = cancel_visible || now < _brave_proceed_guard_until;

  // เช็ค ALWAYS_CLICK_TEMPLATES ก่อนเสมอ เช่น เจอ "แตะเพื่อข้าม" มุมขวาบนให้คลิกทันที
  std::vector<std::string> names;
  if (quick) {
    names = {"tap_to_skip",         "tap_to_skip2",
             "loading_start_btn",   "mount_confirm_btn",
             "proceed_btn",         "proceed_btn_alt",
             "tutorial_hand_function", "tutorial_hand_brave_reward",
             "tutorial_hand_newquest", "tutorial_hand_forge_go",
             "tutorial_hand_skill_menu"};
    names.insert(names.end(), extra.begin(), extra.end());
    names.insert(names.end(), popup_templates.begin(), popup_templates.end());
  } else {
    names = ALWAYS_CLICK_TEMPLATES;
    names.insert(names.end(), extra.begin(), extra.end());
    names.insert(names.end(), popup_templates.begin(), popup_templates.end());
  }
  if (blocked_proceed) {
    names.erase(std::remove_if(names.begin(), names.end(),
                               [](const std::string& n) {
                                 return std::find(PROCEED_BTN_TEMPLATES.begin(),
                                                  PROCEED_BTN_TEMPLATES.end(),
                                                  n) != PROCEED_BTN_TEMPLATES.end();
                               }),
                names.end());
  }
  std::optional<Match> m;
  std::vector<std::string> remaining = names;
  while (!remaining.empty()) {
    auto cand = find_any(sc, remaining);
    if (!cand) break;
    if (_same_popup_spot(cand->name, *cand)) {
      _popup_repeat_count += 1;
    } else {
      _popup_repeat_name = cand->name;
      _popup_repeat_pos = std::make_pair(cand->x, cand->y);
      _popup_repeat_count = 1;
      _popup_repeat_warned = false;
    }
    if (_popup_repeat_count > POPUP_REPEAT_LIMIT) {
      if (!_popup_repeat_warned) {
        _popup_repeat_warned = true;
        log_warning(fmt(
            "template '%s' ตรงจุดเดิมซ้ำ %d ครั้งแต่หน้าจอไม่เปลี่ยน -> ข้าม (น่าจะจับภาพผิด)",
            cand->name.c_str(), POPUP_REPEAT_LIMIT));
      }
      remaining.erase(
          std::remove(remaining.begin(), remaining.end(), cand->name), remaining.end());
      continue;
    }
    m = cand;
    break;
  }
  if (!m) {
    if (_popup_repeat_count > POPUP_REPEAT_LIMIT && _popup_repeat_name.has_value()) {
      // ยังเห็น template เดิมค้างอยู่ไหม? ถ้าหายไป/ย้ายที่แล้วค่อยล้างสถานะ suppression
      const std::string name = *_popup_repeat_name;
      std::optional<Match> still;
      if (vision->exists(name)) still = vision->find(sc, name);
      if (!still || !_same_popup_spot(name, *still)) _reset_popup_repeat();
    } else {
      _reset_popup_repeat();
    }
    return std::nullopt;
  }
  if (m->name == "tutorial_hand_newquest") {
    // มือ "เปิดเควสใหม่แล้ว" อาจโผล่ค้างอยู่หลังป็อปอัป/หน้าต่างบัง -> ถ้ามีป็อปอัปให้ปิดป็อปอัปก่อน
    auto pm = find_any(sc, popup_templates);
    if (pm) m = pm;
  }
  tap(*m);
  if (std::find(PROCEED_BTN_TEMPLATES.begin(), PROCEED_BTN_TEMPLATES.end(), m->name) !=
      PROCEED_BTN_TEMPLATES.end()) {
    _brave_proceed_pressed = true;
    _brave_proceed_guard_until = now_sec() + 1.8;
    log_info(
        "กด 'ดำเนินการ' แล้ว -> จะไม่กดซ้ำระหว่างที่ปุ่มยังเป็น 'ยกเลิก' (ถ้ากลับเป็น 'ดำเนินการ' "
        "จะกดใหม่ได้)");
  }
  sleep_human(0.5, 1.2);
  return m;
}

bool RagnarokBot::handle_auto_battle(const cv::Mat& screen) {
  // เปิด auto battle: กดปุ่ม 'อัตโนมัติ' -> เลือก 'มอนสเตอร์ทั้งหมด'
  // - ถ้ามีเควสอยู่ (เห็นแผงรายการเป้าหมาย) จะไม่กดอัตโนมัติเลย **ยกเว้น** อยู่ใน Trial Dungeon
  // - ต้องแน่ใจว่าไม่มีแผงเควสติดกันอย่างน้อย 2 ครั้ง (กันภาพ transient ตอนเปลี่ยนฉาก)
  // Brave Trials: ถ้าปุ่มซ้ายกำลังเป็น "ยกเลิก" หรือเพิ่งกด "ดำเนินการ" -> ห้ามกดปุ่มอัตโนมัติ
  if (_find(screen, BRAVE_CANCEL_LABEL_TEMPLATE).has_value()) {
    _brave_proceed_pressed = true;
    _brave_cancel_state_seen = true;
    return false;
  }
  if (_brave_proceed_pressed) return false;
  // ถ้ามีปุ่ม "ดำเนินการ" (เช่น ในสนาม Brave Trials) ห้ามแตะปุ่มอัตโนมัติ -> ให้ handle_popups กด "ดำเนินการ" แทน
  for (const auto& name : PROCEED_BTN_TEMPLATES) {
    if (vision->exists(name) && vision->find(screen, name).has_value()) return false;
  }
  if (has_quest_tracker(screen) && !in_trial_dungeon(screen)) {
    _no_quest_frames = 0;
    return false;
  }
  _no_quest_frames += 1;
  if (_no_quest_frames < 2) return false;
  // ถ้า auto เปิดอยู่แล้ว (ข้อความบนปุ่มเป็น "ยกเลิก") ห้ามกดซ้ำ ไม่งั้นจะกลายเป็นสลับเปิด-ปิด
  if (vision->exists(AUTO_BATTLE_ON_LABEL)) {
    if (vision->find(screen, AUTO_BATTLE_ON_LABEL).has_value()) return false;
  }
  if (vision->exists(AUTO_TARGET_ALL_TEMPLATE)) {
    auto m = vision->find(screen, AUTO_TARGET_ALL_TEMPLATE);
    if (m) {
      log_info("เลือกเป้าหมาย auto: มอนสเตอร์ทั้งหมด");
      tap(*m);
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  if (vision->exists(AUTO_BATTLE_OFF_LABEL)) {
    // หลังกดปุ่มอัตโนมัติ ต้องรอให้แผงเลือกเป้าหมายขึ้นก่อน ไม่งั้นจะกดซ้ำแล้วปิดแผงเอง
    if (now_sec() < _auto_tap_ready_at) return false;
    auto m = vision->find(screen, AUTO_BATTLE_OFF_LABEL);
    if (m) {
      log_info("กดปุ่มอัตโนมัติ (auto battle)");
      const auto c = m->center();
      tap_at(c.first + 4, c.second + AUTO_BUTTON_LABEL_DY, "อัตโนมัติ");
      _auto_tap_ready_at = now_sec() + 1.2;
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  return false;
}

}  // namespace hail_hydra
