// Port of Forge / Wish / Pet menu / photo mode handlers from bot/automation.py.

#include "bot/bot_util.h"
#include "bot/engine.h"

namespace hail_hydra {

using bot_detail::fmt;

bool RagnarokBot::handle_forge(const cv::Mat& screen) {
  // หน้า Forge: ทำตาม tutorial ให้ครบ (Wishlist -> เลือกการ์ดแรก -> ปิด -> Forge -> แทนที่ -> ย้อนกลับ)
  if (!_find(screen, FORGE_TITLE_TEMPLATE)) {
    _forge_done = false;
    return false;
  }
  // 1) ป็อปอัป Wishlist
  if (_find(screen, FORGE_POPUP_TITLE)) {
    if (_find(screen, FORGE_POPUP_CHECKED)) {
      log_info("Forge: ปิดหน้าต่าง Wishlist");
      tap_at(FORGE_POPUP_CLOSE_POINT[0], FORGE_POPUP_CLOSE_POINT[1], "ปิด Wishlist");
    } else {
      log_info("Forge: เลือกการ์ดสกิลพิเศษใน Wishlist (การ์ดแรก)");
      tap_at(FORGE_CARD1_POINT[0], FORGE_CARD1_POINT[1], "เลือกการ์ด Wishlist");
    }
    sleep_human(0.8, 1.4);
    return true;
  }
  // 2) หน้าผลลัพธ์ "สร้างสำเร็จ"
  auto m = _find(screen, FORGE_RESULT_REPLACE);
  if (m) {
    log_info("Forge: สร้างสำเร็จ -> กด 'แทนที่' สวมอุปกรณ์ใหม่");
    const auto c = m->center();
    tap_at(c.first, c.second, "แทนที่");
    _forge_done = true;
    sleep_human(1.0, 1.8);
    return true;
  }
  // 3) ทำครบแล้ว -> ออกจากหน้า Forge
  if (_forge_done) {
    log_info("Forge: ทำครบแล้ว -> กดย้อนกลับออกจากหน้า Forge");
    tap_at(FORGE_BACK_POINT[0], FORGE_BACK_POINT[1], "ออกจาก Forge");
    _forge_done = false;
    sleep_human(1.0, 1.8);
    return true;
  }
  // 4) เลือกสกิล Wishlist แล้ว -> กด Forge
  if (_find(screen, FORGE_WISHLIST_SELECTED)) {
    log_info("Forge: กดปุ่ม Forge เพื่อสร้างอุปกรณ์ 1 ชิ้น");
    tap_at(FORGE_GO_POINT[0], FORGE_GO_POINT[1], "Forge");
    sleep_human(1.2, 2.0);
    return true;
  }
  // 5) ยังไม่ได้เลือก Wishlist -> เปิด Wishlist ก่อน
  if (_find(screen, FORGE_WISHLIST_BTN)) {
    log_info("Forge: เปิด Wishlist เลือกสกิลพิเศษ");
    tap_at(FORGE_WISHLIST_POINT[0], FORGE_WISHLIST_POINT[1], "Wishlist");
    sleep_human(0.8, 1.4);
    return true;
  }
  // 6) อยู่หน้า Forge แต่ปุ่ม Wishlist ถูกมือ tutorial บัง (match ไม่ได้) -> แตะตำแหน่ง Wishlist โดยตรง
  log_info("Forge: ปุ่ม Wishlist ถูก tutorial บัง -> แตะตำแหน่ง Wishlist");
  tap_at(FORGE_WISHLIST_POINT[0], FORGE_WISHLIST_POINT[1], "Wishlist");
  sleep_human(0.8, 1.4);
  return true;
}

bool RagnarokBot::handle_wish(const cv::Mat& screen) {
  // หน้า Wish (สุ่ม Pet): เลือก Wishlist 2 ตัว -> กดฟรีอธิษฐาน / x10 อธิษฐาน 10 ครั้ง -> รับ Pet -> ออก
  // ออกจากหน้า Wish/Pet กลับเข้าเกมหรือหน้า Pet แล้ว -> อนุญาตให้กด x10 ได้อีกครั้งในการเข้าครั้งถัดไป
  if (_wish_x10_used && !_find(screen, WISH_TITLE_TEMPLATE) &&
      (has_quest_tracker(screen) || _find(screen, PET_TITLE_TEMPLATE) ||
       _find(screen, MENU_OPEN_BTN_TEMPLATE))) {
    _wish_x10_used = false;
  }
  // 0) หน้าผลการสุ่ม (ไม่มีหัวข้อ Wish) -> กด "รับ"
  for (const auto& tpl : {std::string(WISH_RECEIVE_TEMPLATE), std::string(WISH_RESULT_CLAIM_TEMPLATE),
                          std::string("wish_result_claim_x10")}) {
    auto m = _find(screen, tpl);
    if (m) {
      log_info("Wish: สุ่มได้ Pet -> กด 'รับ'");
      tap(*m);
      sleep_human(1.0, 1.8);
      return true;
    }
  }
  // 1) ป็อปอัปเลือก Wishlist Pet (เช็คก่อนหัวข้อ Wish เพราะหัวข้อด้านหลังจะถูกมืดจน match ไม่ได้)
  if (_find(screen, WISHLIST_POPUP_TEMPLATE)) {
    if (_wish_step < static_cast<int>(WISH_PET_POINTS.size())) {
      const int x = WISH_PET_POINTS[static_cast<size_t>(_wish_step)][0];
      const int y = WISH_PET_POINTS[static_cast<size_t>(_wish_step)][1];
      _wish_step += 1;
      log_info(fmt("Wish: เลือก Pet ที่ปรารถนา #%d", _wish_step));
      tap_at(x, y, "เลือก Pet Wishlist");
    } else {
      _wish_step = 0;
      log_info("Wish: ปิดป็อปอัป Wishlist");
      tap_at(WISH_POPUP_CLOSE_POINT[0], WISH_POPUP_CLOSE_POINT[1], "ปิด Wishlist");
    }
    sleep_human(0.6, 1.0);
    return true;
  }
  if (!_find(screen, WISH_TITLE_TEMPLATE)) {
    _wish_step = 0;
    return false;
  }
  // 2) หลังสุ่มได้ Pet -> กด "รับ"
  auto m = _find(screen, WISH_RECEIVE_TEMPLATE);
  if (m) {
    log_info("Wish: สุ่มได้ Pet -> กด 'รับ'");
    tap(*m);
    sleep_human(1.0, 1.8);
    return true;
  }
  // 3) ปุ่ม "ฟรี อธิษฐาน 1 ครั้ง"
  m = _find(screen, WISH_FREE_BTN_TEMPLATE);
  if (m) {
    log_info("Wish: กด 'ฟรี อธิษฐาน 1 ครั้ง'");
    tap(*m);
    sleep_human(1.5, 2.5);
    return true;
  }
  // 3.5) เควส "อธิษฐาน 10 ครั้ง": กดปุ่ม "x10 อธิษฐาน 10 ครั้ง" (ครั้งเดียวต่อการเข้าใช้ Wish 1 ครั้ง)
  m = _find(screen, WISH_X10_BTN_TEMPLATE);
  if (m && !_wish_x10_used) {
    log_info("Wish: กด 'x10 อธิษฐาน 10 ครั้ง' (เควสอธิษฐาน 10 ครั้ง)");
    tap(*m);
    _wish_x10_used = true;
    sleep_human(1.5, 2.5);
    return true;
  }
  // 4) ไม่มีสิทธิ์ฟรีแล้ว / อธิษฐาน x10 ครบแล้ว -> ออกจากหน้า Wish
  log_info("Wish: ออกจากหน้า Wish");
  tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ออกจาก Wish");
  sleep_human(0.8, 1.4);
  return true;
}

bool RagnarokBot::handle_pet_menu(const cv::Mat& screen) {
  // เมนู Pet: อัปเกรด Pet 1 ครั้ง (ภาพรวม -> การ์ด -> อัปเกรด -> ตัวอย่าง -> ปุ่มอัปเกรด -> ย้อนกลับออก)
  auto title = _find(screen, PET_TITLE_TEMPLATE);
  auto detail = _find(screen, PET_DETAIL_UPGRADE_TEMPLATE);
  auto overview = _find(screen, PET_OVERVIEW_ACTIVE_TEMPLATE);
  auto upgrade_title = _find(screen, PET_UPGRADE_TITLE_TEMPLATE);
  if (!upgrade_title) upgrade_title = _find(screen, "pet_upgrade_title2");
  auto preview_btn = _find(screen, PET_UPGRADE_PREVIEW_TEMPLATE);
  if (!title && !detail && !upgrade_title && !preview_btn) {
    // ไม่ได้อยู่ในเมนู Pet แล้ว — ถ้ากลับเข้าเกมปกติ (เห็นแผงเควส) ค่อยล้างสถานะ "อัปเกรดแล้ว"
    if (_pet_upgraded && has_quest_tracker(screen)) {
      _pet_upgraded = false;
    }
    return false;
  }
  if (preview_btn) {
    if (_pet_upgraded) {
      // กดอัปเกรดไปแล้วแต่ยังอยู่หน้าตัวอย่าง (เช่นเลเวลเต็ม/วัสดุไม่พอ) -> ย้อนกลับออก ไม่คลิกซ้ำ
      log_info("Pet: ยังอยู่หน้าตัวอย่างหลังกดอัปเกรด (อาจเลเวลเต็ม/ของไม่พอ) -> ย้อนกลับ");
      tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ย้อนกลับ (Pet)");
      sleep_human(1.0, 1.6);
      return true;
    }
    log_info("Pet: กดปุ่มอัปเกรดในหน้าตัวอย่าง");
    tap(*preview_btn);
    _pet_upgraded = true;
    sleep_human(2.0, 3.0);
    return true;
  }
  if (upgrade_title) {
    // อยู่หน้าอัปเกรดแต่ไม่เจอปุ่มอัปเกรด (เช่นเลเวลเต็ม/ขึ้นอนิเมชันค้าง) -> ย้อนกลับออก
    log_info("Pet: หน้าอัปเกรดไม่มีปุ่ม/เลเวลเต็ม -> ย้อนกลับ");
    _pet_upgraded = true;
    tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ย้อนกลับ (Pet)");
    sleep_human(1.0, 1.6);
    return true;
  }
  if (detail) {
    if (_pet_upgraded) {
      log_info("Pet: อัปเกรดแล้ว -> ย้อนกลับออกจากหน้ารายละเอียด");
      tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ย้อนกลับ (Pet)");
    } else {
      log_info("Pet: เปิดหน้าอัปเกรด Pet");
      tap(*detail);
    }
    sleep_human(1.2, 2.0);
    return true;
  }
  if (overview) {
    if (_pet_upgraded) {
      log_info("Pet: ทำครบแล้ว -> ออกจากเมนู Pet");
      tap_at(BACK_ARROW_POINT[0], BACK_ARROW_POINT[1], "ออกจาก Pet");
    } else {
      log_info("Pet: เลือกการ์ด Lunatic ในแท็บภาพรวม");
      tap_at(PET_CARD_LUNATIC_POINT[0], PET_CARD_LUNATIC_POINT[1], "การ์ด Lunatic");
    }
    sleep_human(0.8, 1.4);
    return true;
  }
  if (title) {
    log_info("Pet: สลับไปแท็บภาพรวม");
    tap_at(PET_OVERVIEW_TAB_POINT[0], PET_OVERVIEW_TAB_POINT[1], "แท็บภาพรวม");
    sleep_human(0.8, 1.4);
    return true;
  }
  return false;
}

bool RagnarokBot::handle_photo_mode(const cv::Mat& screen) {
  // โหมดกล้องถ่ายรูป: กดชัตเตอร์ (รูปกล้องขวาล่าง) -> ปิดภาพตัวอย่าง (X) -> ย้อนกลับออกจากโหมดกล้อง
  // 1) หน้าภาพตัวอย่างหลังกดถ่าย -> ปิดด้วย X เพื่อกลับเข้าโหมดกล้อง
  if (vision->exists(PHOTO_PREVIEW_CLOSE)) {
    auto m = vision->find(screen, PHOTO_PREVIEW_CLOSE);
    if (m) {
      log_info("โหมดกล้อง: ปิดภาพตัวอย่างหลังถ่ายรูป");
      const auto c = m->center();
      tap_at(c.first, c.second, "ปิดภาพตัวอย่าง");
      sleep_human(0.8, 1.4);
      return true;
    }
  }
  // 2) โหมดกล้อง
  if (vision->exists(CAMERA_MODE_TITLE)) {
    auto m = vision->find(screen, CAMERA_MODE_TITLE);
    if (m) {
      if (!_photo_taken && vision->exists(PHOTO_SHUTTER_BTN)) {
        auto s = vision->find(screen, PHOTO_SHUTTER_BTN);
        if (s) {
          log_info("โหมดกล้อง: กดปุ่มถ่ายรูป (ชัตเตอร์ขวาล่าง)");
          tap(*s);
          _photo_taken = true;
          sleep_human(1.0, 1.8);
          return true;
        }
      }
      // ถ่ายแล้ว หรือไม่เจอชัตเตอร์ -> ย้อนกลับออกจากโหมดกล้อง
      log_info("โหมดกล้อง: ย้อนกลับออกจากกล้อง");
      tap_at(CAMERA_BACK_POINT[0], CAMERA_BACK_POINT[1], "ย้อนกลับจากโหมดกล้อง");
      _photo_taken = false;
      sleep_human(1.0, 1.8);
      return true;
    }
  }
  // ไม่อยู่ในโหมดกล้อง/ภาพตัวอย่าง -> รีเซ็ตสถานะถ่ายรูป
  _photo_taken = false;
  return false;
}

}  // namespace hail_hydra
