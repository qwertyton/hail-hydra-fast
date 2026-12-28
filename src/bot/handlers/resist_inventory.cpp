// Port of resist-soldier quest and inventory/map close handlers from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"
#include "core/time_util.h"

#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

using bot_detail::fmt;

bool RagnarokBot::handle_resist_soldier(const cv::Mat& screen) {
  // เควส 'ลองขัดขืนดู' (เอาชนะทหาร): เปิดกระเป๋า -> แท็บ Gear -> แตะธนู -> 'แทนที่' -> ปิดกระเป๋า -> กดปุ่มสกิลเอง
  const bool inv_open = _find(screen, INVENTORY_TITLE_TEMPLATE).has_value();
  const bool tracker = vision->exists(RESIST_SOLDIER_QUEST_TEMPLATE) &&
                       vision->find(screen, RESIST_SOLDIER_QUEST_TEMPLATE).has_value();
  if (tracker) {
    _resist_miss = 0;
    if (!_resist_active) {
      log_info("เจอเควส 'ลองขัดขืนดู' -> เปิดกระเป๋าใส่ธนูแล้วกดใช้สกิลเอง");
    }
    _resist_active = true;
  } else if (_resist_active && inv_open) {
    // ระหว่างอยู่ในกระเป๋า/หน้ารายละเอียดไอเทม แผงเควสจะถูกบัง -> ยังถือว่ายังทำขั้นนี้อยู่
    _resist_miss = 0;
  } else if (_resist_active) {
    // ไม่เจอทั้งแผงเควสและกระเป๋า: อาจเป็นช่วงเปลี่ยนหน้าจอสั้น ๆ -> รอไม่กี่รอบก่อนรีเซ็ต
    _resist_miss += 1;
    if (_resist_miss < 6) return true;
    _resist_active = false;
    _resist_bow_ready = false;
    _resist_miss = 0;
    _resist_bow_tap_at = 0.0;
    _resist_replace_tap_at = 0.0;
    return false;
  }
  if (!_resist_active) return false;

  const double now = now_sec();
  // 1) อยู่ในกระเป๋า
  if (inv_open) {
    // 1.1) หน้ารายละเอียดไอเทม -> กดปุ่ม "แทนที่" (สวมธนู)
    if (now - _resist_replace_tap_at >= RESIST_REPLACE_RETRY_SEC) {
      auto m = vision->find(screen, INVENTORY_EQUIP_REPLACE_TEMPLATE, RESIST_REPLACE_MIN_SCORE);
      if (m && now - _resist_bow_tap_at >= RESIST_POPUP_SETTLE_SEC) {
        log_info("กระเป๋า: กด 'แทนที่' เพื่อสวมธนู");
        tap(*m);
        _resist_replace_tap_at = now_sec();
        sleep_human(1.0, 1.6);
        return true;
      }
    }
    // 1.2) ช่องอาวุธซ้ายเป็นธนูแล้ว -> สวมเสร็จ ปิดกระเป๋าไปสู้
    if (_find(screen, INVENTORY_BOW_EQUIPPED_TEMPLATE)) {
      _resist_bow_ready = true;
      _resist_bow_tap_at = 0.0;
      _resist_replace_tap_at = 0.0;
      log_info("สวมธนูเรียบร้อย -> ปิดกระเป๋า");
      tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ปิดหน้าช่องเก็บของหลังสวมธนู");
      sleep_human(0.8, 1.4);
      return true;
    }
    // 1.3) เจอไอเทมธนูในตาราง -> แตะเปิดรายละเอียด (เฉพาะตอนยังไม่ถูกเลือก)
    if (now - _resist_bow_tap_at >= RESIST_BOW_RETRY_SEC) {
      auto m = vision->find(screen, INVENTORY_BOW_TEMPLATE, RESIST_BOW_MIN_SCORE);
      if (m) {
        log_info("กระเป๋า: เจอธนู 'เคปซิโบว์' -> แตะเพื่อสวม");
        tap(*m);
        _resist_bow_tap_at = now_sec();
        sleep_human(0.8, 1.4);
        return true;
      }
    }
    // 1.35) เพิ่งแตะธนู/แทนที่ -> รอแอนิเมชันและผลลัพธ์ก่อน อย่าสลับแท็บหรือแตะซ้ำ
    if (now - _resist_replace_tap_at < RESIST_REPLACE_RETRY_SEC) return true;
    if (now - _resist_bow_tap_at < RESIST_BOW_RETRY_SEC) return true;
    if (_find(screen, INVENTORY_BOW_TEMPLATE)) {
      // เห็นไอเทมธนูแบบถูกเลือกอยู่ (คะแนนต่ำกว่าเกณฑ์แตะ) = ป็อปอัปยังเปิดไม่เสร็จ -> รอต่อ
      return true;
    }
    // 1.4) ยังไม่เจอธนู (อยู่แท็บอื่น เช่น ใช้บ่อย) -> ไปแท็บ Gear
    log_info("กระเป๋า: สลับไปแท็บ Gear");
    tap_at(INVENTORY_GEAR_TAB_POINT[0], INVENTORY_GEAR_TAB_POINT[1], "แท็บ Gear");
    sleep_human(0.8, 1.4);
    return true;
  }

  // 2) ยังไม่ได้สวมธนู -> เปิดกระเป๋าจากไอคอนกระเป๋ามุมขวาบน
  if (!_resist_bow_ready) {
    auto m = _find(screen, INVENTORY_OPEN_BTN_TEMPLATE);
    if (m) {
      log_info("เควส 'ลองขัดขืนดู': เปิดกระเป๋า");
      tap(*m);
    } else {
      tap_at(INVENTORY_OPEN_FALLBACK_POINT[0], INVENTORY_OPEN_FALLBACK_POINT[1], "เปิดกระเป๋า");
    }
    sleep_human(1.0, 1.6);
    return true;
  }

  // 3) สวมธนูแล้ว -> กดปุ่มสกิลเอง (ไม่ใช้ auto battle เพราะมีแผงเควสอยู่)
  _resist_taps += 1;
  if (_resist_taps % 3 == 0) {
    const int qx = cfg.quest_click_point[0];
    const int qy = cfg.quest_click_point[1];
    tap_at(qx, qy, "เดินเข้าใกล้เป้าหมาย (ลองขัดขืนดู)");
    sleep_human(0.8, 1.3);
    return true;
  }
  tap_at(RESIST_SKILL_BTN_POINT[0], RESIST_SKILL_BTN_POINT[1], "กดใช้สกิล (ธนู)");
  sleep_human(0.5, 0.9);
  return true;
}

bool RagnarokBot::handle_inventory_close(const cv::Mat& screen) {
  // หน้าช่องเก็บของ (เป๋า) / แผนที่ ที่ไม่มีมือแนะนำแล้ว -> กดลูกศรย้อนกลับเพื่อกลับเข้าเกม
  const std::vector<std::pair<std::string, std::string>> entries = {
      {INVENTORY_TITLE_TEMPLATE, "ช่องเก็บของ (เป๋า)"},
      {MAP_TITLE_TEMPLATE, "แผนที่"},
      {"shop_title", "ร้านค้า"},
      {"growth_title", "หัวข้อ/ของรางวัลการฝึกฝน"},
  };
  std::vector<std::string> names;
  names.reserve(entries.size());
  for (const auto& [name, label] : entries) {
    (void)label;
    names.push_back(name);
  }
  if (auto m = find_any(screen, names)) {
    std::string label;
    for (const auto& [name, text] : entries) {
      if (name == m->name) {
        label = text;
        break;
      }
    }
    log_info(fmt("หน้า%s -> กดย้อนกลับออกจากหน้า", label.c_str()));
    tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ปิดหน้า" + label);
    sleep_human(0.8, 1.4);
    return true;
  }
  return false;
}

}  // namespace hail_hydra
