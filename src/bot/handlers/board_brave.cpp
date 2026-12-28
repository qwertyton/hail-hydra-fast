// Port of quest board / assignment search / death screen / Brave Trials /
// dungeon entry / dungeon test handlers from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"
#include "core/time_util.h"

#include <algorithm>

namespace hail_hydra {

using bot_detail::fmt;

bool RagnarokBot::handle_board_confirm(const cv::Mat& screen) {
  // กล่องยืนยัน 'เริ่มงานมอบหมาย' ของบอร์ดเควส -> กดปุ่มยืนยันสีน้ำเงิน
  auto m = _find(screen, BOARD_CONFIRM_TEMPLATE);
  if (m) {
    log_info("ยืนยันเริ่มงานมอบหมาย (บอร์ดเควส)");
    tap(*m);
    sleep_human(1.2, 2.0);
    return true;
  }
  return false;
}

bool RagnarokBot::handle_board_quest(const cv::Mat& screen) {
  // บอร์ดเควส:
  // - หน้าบอร์ด -> กด 'เริ่มงานมอบหมาย'; ถ้ามีงานมอบหมายค้างอยู่จะเลื่อนหา '[งานมอบหมาย]' ด้านซ้าย
  // - การ์ดกิจกรรม 'บอร์ดเควส' -> กด 'ไป'
  // 0) อยู่หน้าบอร์ดเควสจริง ๆ -> จัดการหน้านี้ก่อน
  if (_find(screen, BOARD_TITLE_TEMPLATE)) {
    _board_activity_clicked_at = 0.0;
    auto m = _find(screen, BOARD_START_TEMPLATE);
    if (m) {
      log_info("หน้าบอร์ดเควส: กด 'เริ่มงานมอบหมาย'");
      tap(*m);
      sleep_human(1.0, 1.8);
      return true;
    }
    // ไม่มีปุ่มเริ่มงาน (อาจมีงานมอบหมายค้างอยู่) -> เลื่อนหา '[งานมอบหมาย]' ฝั่งซ้าย
    if (_board_assignment_search_until <= 0.0) {
      _board_assignment_search_until = now_sec() + 12.0;
      _board_assignment_scroll_step = 0;
    }
    if (handle_board_assignment_search(screen)) return true;
    // หาไม่เจอ/หมดเวลา -> ออกจากหน้าบอร์ด แล้วไปค้นหาที่แผงเควสซ้ายในเกม
    log_info("หน้าบอร์ดเควส: ไม่พบ '[งานมอบหมาย]' -> ย้อนกลับไปหาในแผงเควสซ้าย");
    tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ออกจากหน้าบอร์ดเควส");
    _board_activity_ignore_until = now_sec() + 180.0;
    _board_assignment_search_until = now_sec() + 18.0;
    _board_assignment_scroll_step = 0;
    sleep_human(0.8, 1.4);
    return true;
  }

  if (now_sec() < _board_activity_ignore_until) {
    // เพิ่งพบว่าเข้าบอร์ดไม่ได้ (มีงานมอบหมายค้าง) -> ไม่แตะการ์ดซ้ำ
    _board_activity_clicked_at = 0.0;
    return false;
  }
  if (vision->exists(BOARD_ACTIVITY_TEMPLATE)) {
    auto m = vision->find(screen, BOARD_ACTIVITY_TEMPLATE);
    if (m) {
      if (_board_activity_clicked_at > 0) {
        if (now_sec() - _board_activity_clicked_at < 2.5) {
          // เพิ่งกดไป -> รอเกมเปลี่ยนหน้า
          return true;
        }
        _board_activity_clicked_at = 0.0;
        _board_activity_tries = 0;
        _board_activity_ignore_until = now_sec() + 180.0;
        _board_assignment_search_until = now_sec() + 18.0;
        _board_assignment_scroll_step = 0;
        log_info(
            "การ์ดบอร์ดเควสเข้าไม่ได้ (มีงานมอบหมายค้างอยู่) -> ข้ามการ์ดบอร์ด แล้วเลื่อนหา "
            "'[งานมอบหมาย]' ที่แผงซ้าย");
        tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ออกจากหน้ากิจกรรม");
        sleep_human(0.8, 1.4);
        return true;
      }
      _board_activity_clicked_at = now_sec();
      _board_activity_tries += 1;
      log_info("เจอการ์ดกิจกรรม 'บอร์ดเควส' -> กดไปที่บอร์ด");
      tap(*m);
      sleep_human(1.0, 1.8);
      return true;
    }
  } else {
    _board_activity_clicked_at = 0.0;
    _board_activity_tries = 0;
  }
  return false;
}

bool RagnarokBot::handle_board_assignment_search(const cv::Mat& screen) {
  // ค้นหา '[งานมอบหมาย]' ที่แผง/list ด้านซ้าย: ถ้าไม่เห็นให้เลื่อนขึ้น-ลงสลับกันจนเจอหรือหมดเวลา
  if (_board_assignment_search_until <= 0.0) return false;
  if (now_sec() >= _board_assignment_search_until) {
    _board_assignment_search_until = 0.0;
    _board_assignment_scroll_step = 0;
    return false;
  }
  auto m = _find(screen, QUEST_BOARD_ASSIGNED_LABEL_TEMPLATE);
  if (m) {
    log_info("เจอ '[งานมอบหมาย]' ด้านซ้าย -> กดเลือกงานมอบหมาย");
    tap(*m);
    _board_assignment_search_until = 0.0;
    _board_assignment_scroll_step = 0;
    sleep_human(0.8, 1.4);
    return true;
  }
  const int step = _board_assignment_scroll_step;
  if (!_can_act_on_game()) return true;
  int x1 = 0;
  int y1 = 0;
  int x2 = 0;
  int y2 = 0;
  // 0-4 ปัดขึ้นเพื่อดูรายการด้านล่าง, 5-8 ปัดลงกลับไปดูด้านบน
  if (step < 5) {
    x1 = 230;
    y1 = 540;
    x2 = 230;
    y2 = 270;
  } else {
    x1 = 230;
    y1 = 270;
    x2 = 230;
    y2 = 540;
  }
  log_info(fmt("เลื่อนหา '[งานมอบหมาย]' ที่แผงซ้าย (ครั้งที่ %d)", step + 1));
  device->swipe(x1, y1, x2, y2, 450);
  _board_assignment_scroll_step = (step + 1 >= 9) ? 0 : step + 1;
  sleep_plain(0.5);
  return true;
}

bool RagnarokBot::handle_death_screen(const cv::Mat& screen) {
  // หน้าจอตัวละครตาย -> กด 'กลับไปยังจุดบันทึก' เพื่อฟื้นคืนชีพที่จุดเซฟ
  auto m = _find(screen, DEATH_SAVEPOINT_TEMPLATE);
  if (!m) return false;
  log_info("ตัวละครตาย -> กด 'กลับไปยังจุดบันทึก'");
  tap(*m);
  sleep_human(1.0, 1.6);
  return true;
}

bool RagnarokBot::handle_brave_trial(const cv::Mat& screen) {
  // Brave Trials: เริ่มด่าน -> ส่ง Pet ลงสนาม -> เริ่มท้าทาย
  // 1) หน้าจัดทีม Pet: ช่องตำแหน่งว่าง -> แตะรายการ Pet เพื่อส่งลงสนาม
  if (vision->exists(PET_SLOT_EMPTY_TEMPLATE)) {
    auto m = vision->find(screen, PET_SLOT_EMPTY_TEMPLATE);
    if (m) {
      log_info("ส่ง Pet ลงสนาม Brave Trials");
      tap_at(PET_LIST_ENTRY_POINT[0], PET_LIST_ENTRY_POINT[1], "เลือก Pet ลงสนาม");
      sleep_human(1.0, 1.8);
      return true;
    }
  }
  // 2) หน้าจัดทีม Pet: กดเริ่มท้าทาย
  if (vision->exists(BRAVE_TRIAL_CHALLENGE_TEMPLATE)) {
    auto m = vision->find(screen, BRAVE_TRIAL_CHALLENGE_TEMPLATE);
    if (m) {
      log_info("Brave Trials: กดเริ่มท้าทาย");
      tap(*m);
      _brave_start_tries = 0;
      _brave_proceed_pressed = false;
      sleep_human(1.0, 1.8);
      return true;
    }
  }
  // 0) หน้าจอ VICTORY -> กด "ออกจาก Dungeon" ออกมาก่อน
  auto m = _find(screen, BRAVE_VICTORY_EXIT_TEMPLATE);
  if (m) {
    log_info("Brave Trials: ชนะ -> กด 'ออกจาก Dungeon'");
    tap(*m);
    _brave_proceed_pressed = false;
    sleep_human(1.5, 2.5);
    return true;
  }
  // 0.1) หน้าจอ DEFEAT -> กด "ออก" เพื่อกลับหน้าเลือกด่าน
  m = _find(screen, BRAVE_DEFEAT_EXIT_TEMPLATE);
  if (m) {
    log_info("Brave Trials: แพ้ -> กด 'ออก' กลับหน้าเลือกด่าน");
    tap(*m);
    _brave_proceed_pressed = false;
    sleep_human(1.5, 2.5);
    return true;
  }
  // 2.5) ในสนาม: เจอข้อความ "การต่อสู้" บนปุ่ม -> กดเริ่มไฟต์
  if (now_sec() >= _brave_proceed_guard_until &&
      !_find(screen, BRAVE_CANCEL_LABEL_TEMPLATE).has_value() &&
      vision->exists(BRAVE_FIGHT_LABEL)) {
    auto fight = vision->find(screen, BRAVE_FIGHT_LABEL);
    if (fight) {
      const bool in_battle = vision->exists(AUTO_BATTLE_OFF_LABEL) &&
                             vision->find(screen, AUTO_BATTLE_OFF_LABEL).has_value();
      if (!in_battle) {
        log_info("Brave Trials: กดปุ่มการต่อสู้ในสนาม");
        const auto c = fight->center();
        tap_at(c.first, c.second - 28, "การต่อสู้");
        sleep_human(1.0, 1.8);
        return true;
      }
    }
  }
  // 3) หน้าเลือกด่าน: กดเริ่มต่อสู้ (ถ้าเข้าไม่ได้ติด ๆ เช่นเลเวลไม่พอ -> กดย้อนกลับออกมา)
  const bool title_visible = vision->exists(BRAVE_TRIAL_TITLE_TEMPLATE) &&
                             vision->find(screen, BRAVE_TRIAL_TITLE_TEMPLATE).has_value();
  if (title_visible) {
    if (vision->exists(BRAVE_TRIAL_START_TEMPLATE)) {
      auto start = vision->find(screen, BRAVE_TRIAL_START_TEMPLATE);
      if (start) {
        if (now_sec() < _brave_cooldown_until) {
          log_info("เข้า Brave Trials ไม่ได้ (อาจเลเวลไม่พอ) -> ออกก่อน");
          tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ออกจาก Brave Trials");
          _brave_cooldown_until = 0.0;
          _brave_start_tries = 0;
          _brave_proceed_pressed = false;
          return true;
        }
        log_info("Brave Trials: กดเริ่มต่อสู้");
        tap(*start);
        _brave_start_tries += 1;
        _brave_proceed_pressed = false;
        if (_brave_start_tries >= 2) {
          log_warning(
              "กดเริ่มต่อสู้แล้วไม่เข้าด่าน (น่าจะติดเลเวล) -> จะออกจาก Brave Trials ในรอบถัดไป");
          _brave_cooldown_until = now_sec() + 120.0;
        }
        sleep_human(1.0, 1.8);
        return true;
      }
    }
  } else {
    // ไม่อยู่หน้าเลือกด่านแล้ว (เช่น เข้าด่าน/กำลังโหลด) -> รีเซ็ตตัวนับ
    _brave_start_tries = 0;
  }
  return false;
}

bool RagnarokBot::handle_dungeon_entry(const cv::Mat& screen) {
  // ปุ่ม 'Dungeon ทดสอบ' (หน้า Build Master):
  // - ครั้งแรกของบัญชี -> กดเข้าไป (บันทึก trial_entered_ids)
  // - ถ้าเคยเข้าแล้ว -> กดลูกศรย้อนกลับออกจากหน้านั้นแทน
  auto m = _find(screen, BUILD_DUNGEON_TEST_TEMPLATE);
  if (!m) return false;
  const std::string cur = _current_account_id();
  const Json st = _load_state();
  Json entered = st["trial_entered_ids"].is_array() ? st["trial_entered_ids"] : Json::array();
  bool found = false;
  for (const auto& item : entered) {
    if (item.is_string() && item.get<std::string>() == cur) {
      found = true;
      break;
    }
  }
  if (!cur.empty() && found) {
    log_info(fmt(
        "Trial Dungeon เข้าไปแล้ว 1 ครั้ง (account '%s') -> ไม่เข้าซ้ำ กดย้อนกลับออกจากหน้า",
        cur.c_str()));
    tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ออกจากหน้า Dungeon ทดสอบ");
    sleep_human(0.8, 1.4);
    return true;
  }
  if (!cur.empty()) {
    entered.push_back(cur);
    _save_state(Json::object({{"trial_entered_ids", entered}}));
    _trial_marked_for = cur;
  }
  log_info(fmt("เข้า Trial Dungeon ครั้งแรก (account '%s')", cur.empty() ? "?" : cur.c_str()));
  tap(*m);
  sleep_human(1.0, 1.8);
  return true;
}

bool RagnarokBot::handle_dungeon_test(const cv::Mat& screen) {
  // Dungeon ทดสอบสาย (Build Master): เจอหัวเควส '[Dung บททดสอบสาย]' -> กดปุ่มโจมตีมุมขวาล่าง
  if (!vision->exists(DUNGEON_TEST_QUEST_TEMPLATE)) return false;
  if (!vision->find(screen, DUNGEON_TEST_QUEST_TEMPLATE).has_value()) return false;
  if (vision->exists(ATTACK_BTN_TEMPLATE)) {
    auto m = vision->find(screen, ATTACK_BTN_TEMPLATE);
    if (m) {
      log_info("Dungeon ทดสอบ: กดปุ่มโจมตี");
      const auto c = m->center();
      tap_at(c.first, c.second, "โจมตี");
      sleep_human(0.35, 0.7);
      return true;
    }
  }
  log_info("Dungeon ทดสอบ: กดปุ่มโจมตี (จุดคงที่)");
  tap_at(ATTACK_BTN_FALLBACK_POINT[0], ATTACK_BTN_FALLBACK_POINT[1], "โจมตี");
  sleep_human(0.35, 0.7);
  return true;
}

}  // namespace hail_hydra
