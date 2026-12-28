// Port of dialogue / quiz / interact / interrupt / vehicle / generic-back
// handlers from bot/automation.py.

#include "bot/engine.h"
#include "bot/bot_util.h"

namespace hail_hydra {

using bot_detail::fmt;

bool RagnarokBot::handle_dialogue(const cv::Mat& screen) {
  // เจอลูกศรบทสนทนา/คัตซีน -> แตะ 'แตะเพื่อข้าม' มุมขวาบน (ถ้าข้ามไม่ผ่านให้แตะลูกศรต่อ)
  auto m = vision->find(screen, DIALOGUE_TEMPLATE);
  if (!m) {
    _dialogue_skips = 0;
    return false;
  }
  const int sx = cfg.dialogue_skip_point[0];
  const int sy = cfg.dialogue_skip_point[1];
  if (_dialogue_skips == 0) {
    // ลองแตะ "แตะเพื่อข้าม" ก่อนหนึ่งครั้ง
    tap_at(sx, sy, "ข้ามบทสนทนา");
    _dialogue_skips = 1;
  } else {
    // ยังเจอลูกศรอยู่ = ปุ่มข้ามไม่ทำงาน/ไม่มีปุ่มข้าม -> แตะลูกศรเพื่อไปข้อความถัดไป
    const auto c = m->center();
    tap_at(c.first, c.second, "ไปบทสนทนาถัดไป");
  }
  return true;
}

bool RagnarokBot::handle_quiz(const cv::Mat& screen) {
  // เจอคำถามแบบตัวเลือก (เช่น ข้อสอบเปลี่ยนอาชีพ) -> คลิกคำตอบที่ถูกของอาชีพที่เลือก
  for (const auto& name : QUIZ_ANSWER_TEMPLATES) {
    if (!vision->exists(name)) continue;
    auto m = vision->find(screen, name);
    if (m) {
      log_info(fmt("ตอบคำถาม: '%s'", name.c_str()));
      tap(*m);
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  return false;
}

bool RagnarokBot::handle_dialogue_choice(const cv::Mat& screen) {
  // บทสนทนาที่มีปุ่มตัวเลือกด้านขวา -> คลิกตัวเลือกที่กำหนด
  for (const auto& name : DIALOGUE_CHOICE_TEMPLATES) {
    if (!vision->exists(name)) continue;
    auto m = vision->find(screen, name);
    if (m) {
      log_info(fmt("เลือกคำตอบบทสนทนา: '%s'", name.c_str()));
      tap(*m);
      sleep_human(0.8, 1.4);
      if (name == CLASS2_FINAL_CONFIRM_TEMPLATE) {
        // เพิ่งยืนยันเปลี่ยนเป็น Bard ขั้นสุดท้าย — รอเข้าหน้าเกมปกติแล้วค่อยถือว่า Class 2 เสร็จ
        _class2_done_pending = true;
        _save_state(Json::object({{"class2_pending", true}, {"last_screen", "class2_confirm"}}));
        log_info("ยืนยันเปลี่ยนเป็น Bard แล้ว — รอเข้าหน้าเกมเพื่อสลับบัญชีถัดไป");
      }
      return true;
    }
  }
  return false;
}

bool RagnarokBot::handle_interact(const cv::Mat& screen) {
  // เจอปุ่มโต้ตอบลอยข้างตัวละคร (เปิดหีบ/เก็บของ/พูดคุย/ปุ่มเควส) -> คลิก
  for (const auto& name : INTERACT_TEMPLATES) {
    if (!vision->exists(name)) continue;
    auto m = vision->find(screen, name);
    if (!m) continue;
    tap(*m);
    sleep_human(0.6, 1.2);
    return true;
  }
  return false;
}

bool RagnarokBot::handle_interrupt_prompt(const cv::Mat& screen) {
  // เจอปุ่ม 'ขัดจังหวะ' ลอยกลางจอ (ต้องกดให้ทันจังหวะ) -> คลิกทันที
  if (!vision->exists(INTERRUPT_PROMPT_TEMPLATE)) return false;
  auto m = vision->find(screen, INTERRUPT_PROMPT_TEMPLATE);
  if (!m) return false;
  log_info("เจอปุ่ม 'ขัดจังหวะ' กลางจอ -> กดทันที");
  tap(*m);
  sleep_human(0.15, 0.3);
  return true;
}

bool RagnarokBot::handle_vehicle_state(const cv::Mat& screen) {
  // ถ้าขึ้น toast 'ไม่สามารถดำเนินการในสถานะปัจจุบันได้' (ติดสถานะนั่งเลื่อน/พาหนะ) -> กดปุ่มกระโดด/ลงจากพาหนะ
  if (!_find(screen, TOAST_CANNOT_NOW_TEMPLATE)) return false;
  log_info("ติดสถานะพาหนะ/เลื่อน (toast ห้ามทำรายการ) -> กดปุ่มกระโดด/ลงจากพาหนะ");
  tap_at(VEHICLE_DISMOUNT_POINT[0], VEHICLE_DISMOUNT_POINT[1], "ลงจากพาหนะ/เลื่อน");
  sleep_human(0.8, 1.4);
  return true;
}

bool RagnarokBot::handle_generic_back(const cv::Mat& screen) {
  // ถ้าเจอลูกศรย้อนกลับมุมซ้ายบนในหน้าที่ไม่มี handler เฉพาะ (เช่น Insert Card) -> กดออกจากหน้านั้นเลย
  auto m = _find(screen, GENERIC_BACK_ARROW_TEMPLATE);
  if (!m) return false;
  log_info("เจอลูกศรย้อนกลับมุมซ้ายบน (หน้าอื่น เช่น Insert Card) -> กดออกจากหน้า");
  tap(*m);
  sleep_human(0.8, 1.4);
  return true;
}

}  // namespace hail_hydra
