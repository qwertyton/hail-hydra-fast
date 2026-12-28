#pragma once

// Port of bot/automation.py module-level constants (lines 24-324).
// Names, ordering and values mirror the Python reference verbatim so the
// handler code can be diffed against the original line by line.

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

inline const std::vector<std::string> PROCEED_BTN_TEMPLATES = {"proceed_btn", "proceed_btn_alt"};
// หลังกด "ดำเนินการ" ใน Brave Trials ปุ่มซ้ายจะกลายเป็น "ยกเลิก" -> ห้ามกดซ้ำ (ไม่งั้นจะไปยกเลิก/หยุดสถานะที่กำลังทำงาน)
inline constexpr const char* BRAVE_CANCEL_LABEL_TEMPLATE = "brave_cancel_label";  // ข้อความ "ยกเลิก" บนปุ่มซ้าย (white_text)
// ป็อปอัป "เลือกจำนวน" ตอนใช้ไอเทม (เช่น ถุงเงิน): กด MAX ก่อน แล้วค่อยกดยืนยัน
inline constexpr const char* ITEM_QUANTITY_MAX_TEMPLATE = "item_quantity_max_btn";          // ปุ่ม MAX ในป็อปอัปเลือกจำนวน
inline constexpr const char* ITEM_QUANTITY_CONFIRM_TEMPLATE = "item_quantity_confirm_btn";  // ปุ่มยืนยันสีน้ำเงินในป็อปอัปเลือกจำนวน
// Template ที่เจอเมื่อไหร่ให้คลิกทันทีเสมอ (มาก่อนอย่างอื่น)
//   tap_to_skip    = "แตะเพื่อข้าม" มุมขวาบนตอนโหลด
//   tutorial_hand* = รูปมือสอนการเล่น -> คลิกตามตำแหน่งที่มือชี้
inline const std::vector<std::string> ALWAYS_CLICK_TEMPLATES = {
    // รูปมือแนะนำ (tutorial hand) ต้องมาก่อนการคลิกแผงเควสเสมอ — เจอเมื่อไหร่คลิกจุดที่มือชี้ทันที
    "tap_to_skip",
    "tap_to_skip2",
    "loading_start_btn",  // ปุ่ม "เริ่ม" หน้าโหลดเข้าเกมเสร็จ (ยินดีต้อนรับกลับมา...)
    "mount_confirm_btn",  // ปุ่ม "ยืนยันการเลือก" หน้าตัวอย่างพาหนะ (บัญชีใหม่)
    "proceed_btn",  // ปุ่ม "ดำเนินการ" (crossed axes) -> กดดำเนินการอย่างเดียวแทนการกดอัตโนมัติเมื่อเจอทั้งคู่
    "proceed_btn_alt",  // ปุ่ม "ดำเนินการ" อีกสไตล์/ช่วงเวลา (ตัวอักษรหนาต่างจาก proceed_btn)
    "tutorial_hand_function",  // มือชี้ปุ่มเมนูฟังก์ชั่น (สามขีด) มุมขวาบน
    "tutorial_hand_brave_reward",  // มือชี้รางวัลเคลียร์ชั้น Brave Trials -> กดรับรางวัล
    "tutorial_hand_newquest",  // มือชี้ปุ่ม "เควสใหม่" (แจ้งเปิดเควสใหม่) มุมขวาบน
    "tutorial_hand_forge_go",  // มือชี้ปุ่ม Forge (หน้า Forge tutorial)
    "tutorial_hand_skill_menu",  // มือชี้ไอคอน "สกิล" ในเมนูหลัก (ท่าใหม่/บัญชีใหม่)
    "tutorial_hand_autopotion",  // มือชี้ช่องไอเทม "เปิดอุปกรณ์ฟื้นฟูอัตโนมัติ" ในกระเป๋า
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
    // หมายเหตุ: "build_dungeon_test" (ปุ่ม Dungeon ทดสอบ) ถูกย้ายไปจัดการใน handle_dungeon_entry() แล้ว
    // เพราะต้อง "เข้าได้ครั้งเดียวต่อบัญชี" (ถ้าเคยเข้าแล้วให้กดย้อนกลับออก ไม่ใช่คลิกซ้ำทุกครั้งที่เจอ)
};

// ถ้า template เดิม match ที่เดิมซ้ำเกินจำนวนนี้ทั้งที่หน้าจอไม่เปลี่ยน -> ถือว่าจับผิด (false positive)
// แล้วข้าม template นั้นเพื่อไปทำงานอื่นต่อ (เช่น กลับไปคลิกแผงเควส) กันบอทวนคลิกจุดเดิมไม่จบ
inline constexpr int POPUP_REPEAT_LIMIT = 3;
inline constexpr int POPUP_REPEAT_RADIUS = 12;

// Template ที่ถือว่าเป็นป็อปอัป/ปุ่มที่ต้องกดปิดหรือกดยืนยัน (เรียงตามความสำคัญ)
inline const std::vector<std::string> POPUP_TEMPLATES = {
    "item_use_btn",  // ปุ่ม "ใช้" สีน้ำเงินในป็อปอัปไอเทมที่เด้งขึ้นมา -> กดใช้ทันที (ต้องมาก่อนปุ่ม X)
    "popup_confirm",
    "popup_close",
    "popup_event_close",
    "popup_x_red",
    "promo_popup_close",
    "reward_ok",
    "announcement_close",
};

// ปุ่มโต้ตอบลอย ๆ ข้างตัวละคร (เช่น "เปิดหีบสมบัติ", "Dead Branch", "พูดคุย") — ใช้ส่วนหัวโค้งซ้ายของปุ่มเป็น template
inline constexpr const char* INTERACT_TEMPLATE = "interact_pill";
// ปุ่มโต้ตอบเฉพาะเควส (ไอคอน "<!>" ข้างข้อความ เช่น "สังเกตการณ์", "ตามหา Wyman", ...) — ปุ่มเป็นพื้นหลังโปร่งแสง/
// เปลี่ยนสีตามฉากและมีไฟกระพริบ จึงจับเฉพาะไอคอนสีขาวด้วย white_text (ไม่สนพื้นหลังและข้อความที่เปลี่ยนไปตามขั้นเควส)
inline constexpr const char* INTERACT_ICON_TEMPLATE = "interact_icon";
inline const std::vector<std::string> INTERACT_TEMPLATES = {INTERACT_ICON_TEMPLATE, INTERACT_TEMPLATE};
// ปุ่ม "ขัดจังหวะ" ลอยกลางจอ (เควสวันอันแสนธรรมดา - ภาคต้น: ขอบขัดจังหวะการเทมของ Raphis) — ต้องกดทันทีที่โผล่
inline constexpr const char* INTERRUPT_PROMPT_TEMPLATE = "interrupt_prompt";
// ลูกศรสีทองกระพริบกลางจอบน (แสดงตอนบทสนทนา/คัตซีนกำลังรอให้แตะต่อ)
inline constexpr const char* DIALOGUE_TEMPLATE = "dialogue_next";
// ตัวเลือกอาชีพในหน้าจอเลือกคลาส/ทดลองอาชีพ (เรียงตามลำดับความสำคัญ)
//   class_option_bard  = คลาส 2 -> นักดนตรี (Bard)
//   class_option_archer = คลาส 1 -> นักธนู (Archer)
// ถ้าไฟล์ template ตัวไหนยังไม่มี บอทจะข้ามตัวนั้นไป (สร้างเพิ่มได้ด้วย python bot.py pick)
inline const std::vector<std::string> CLASS_CHOICE_TEMPLATES = {
    "class_option_bard",
    "class_option_archer",
};
// หน้าจอเปลี่ยน Class T1/T2:
//   *_PICK     = การ์ดอาชีพเป้าหมาย "ตอนยังไม่ถูกเลือก" -> คลิกเพื่อเลือก
//   *_SELECTED = การ์ดอาชีพเป้าหมาย "ตอนถูกเลือกแล้ว" (พื้นขาว) -> จะกดยืนยันได้เมื่อเจอตัวนี้เท่านั้น
//   *_ACCEPT   = ปุ่มยืนยัน (เช่น "รับเคส") -> คลิกเฉพาะตอนเลือกอาชีพเป้าหมายไว้แล้ว
// ตอนนี้มีครบสำหรับคลาส 1 = Archer (นักธนู); คลาส 2 = Bard (นักดนตรี) จะทำงานทันทีเมื่อวาง template class_t2_bard*
inline const std::vector<std::string> CLASS_PICK_TEMPLATES = {
    "class_t2_bard",
    "class_t1_archer",
};
inline const std::vector<std::string> CLASS_SELECTED_TEMPLATES = {
    "class_t2_bard_selected",
    "class_t1_archer_selected",
};
inline const std::vector<std::string> CLASS_ACCEPT_TEMPLATES = {
    "class_t1_accept",
    "class_t2_accept",
};
// ปุ่ม "ยืนยัน" ในกล่องยืนยันเปลี่ยนคลาส (ต้องเช็คก่อน popup_close เพราะปุ่ม X ของกล่องนี้หน้าตาเหมือน popup_close)
inline const std::vector<std::string> CLASS_CONFIRM_TEMPLATES = {
    "class_confirm_yes",
};
// ตัวเลือกคำตอบที่ถูกในคำถามระหว่างเควสเปลี่ยนอาชีพ (เช่น "ข้อใดคือสกิลของ Archer?" -> Vulture's Eye)
// ถ้าเจอตัวเลือกไหนในลิสต์นี้บนจอ ให้คลิกตอบทันที
inline const std::vector<std::string> QUIZ_ANSWER_TEMPLATES = {
    "quiz_vultures_eye",
    "quiz_falcon",
    "quiz_blitz_beat",
    "quiz_t2_alchemist",        // ข้อสอบ Class 2: "ข้อใดไม่ใช่ Class ที่เป็น Job Change ครั้งที่ 2 ของ Archer" -> Alchemist
    "quiz_t2_double_strafe",    // ข้อสอบ Class 2: "ข้อใดคือสกิลของ Archer" -> Double Strafe
    "quiz_t2_adl_hunter",       // ข้อสอบ Class 2: "ข้อใดไม่ใช่สายที่ปลดล็อกหลัง Job Change ครั้งที่ 2" -> ADL Hunter
    "quiz_bard_idun",           // ข้อสอบ Bard (Aiello): สกิลตั้งต้นของ A Poem of Bragi -> The Apple of Idun
    "quiz_bard_assassin_buff",  // ข้อสอบ Bard (Aiello): Assassin Cross of Sunset มีผลอย่างไร -> มอบบัฟให้เพื่อนร่วมทีม
};
// เมนูสกิล (เปิดขึ้นเองตอนเควส [Class] Job Change ขั้น "อัปเกรดสกิล")
//   skill_menu_title = หัวมุมซ้ายบนของหน้า "สกิล"
//   skill_plus       = ปุ่ม + เพิ่มเลเวลสกิล (สกิล Novice)
//   skill_confirm    = ปุ่ม ✓ สีเหลืองยืนยันการใช้แต้ม
inline constexpr const char* SKILL_MENU_TEMPLATE = "skill_menu_title";
inline constexpr const char* SKILL_PLUS_TEMPLATE = "skill_plus";            // ปุ่ม + ของสกิล Novice (แท็บพื้นฐาน)
inline constexpr const char* SKILL_T1_PLUS_TEMPLATE = "skill_t1_plus";      // ปุ่ม + ของสกิล T1 (Double Strafe ฯลฯ)
inline constexpr const char* SKILL_APPLY_ALL_TEMPLATE = "skill_apply_all";  // ปุ่ม "อัปแต้มทั้งหมด" ในหน้า T1
inline constexpr const char* SKILL_CONFIRM_TEMPLATE = "skill_confirm";
inline constexpr std::array<int, 2> SKILL_BACK_POINT = {65, 50};
// ปุ่ม "อัตโนมัติ" (auto battle) ข้างหน้าจอ + แผงตั้งค่าเป้าหมายมอนสเตอร์
//   auto_label_off  = ข้อความ "อัตโนมัติ" (white_text) ตอนยังไม่เปิด -> คลิกปุ่มเพื่อเปิด
//   auto_label_on   = ข้อความ "ยกเลิก" (white_text) ตอนเปิดอยู่ -> ห้ามคลิกซ้ำ
//   (ใช้ข้อความแทนภาพปุ่มทั้งปุ่ม เพราะพื้นหลังปุ่มโปร่งใส เปลี่ยนตามฉากแล้ว match ไม่ชัวร์)
//   auto_target_all = ปุ่ม "มอนสเตอร์ทั้งหมด" ตอนยังไม่ถูกเลือก (สีเทา) -> คลิกเพื่อเลือกมอนสเตอร์ทั้งหมด
inline constexpr const char* AUTO_BATTLE_OFF_LABEL = "auto_label_off";
inline constexpr const char* AUTO_BATTLE_ON_LABEL = "auto_label_on";
inline constexpr const char* AUTO_TARGET_ALL_TEMPLATE = "auto_target_all";
// ปุ่มอัตโนมัติอยู่เหนือข้อความขึ้นไปประมาณ 24px
inline constexpr int AUTO_BUTTON_LABEL_DY = -24;
// ข้อความ "รายการเป้าหมาย" บนแผงเควสซ้ายบน (white_text) — ใช้เช็คว่าตอนนี้มีเควสให้ทำอยู่หรือไม่
// ถ้ามีเควสอยู่ บอทจะไม่แตะปุ่มอัตโนมัติเลย (ปล่อยให้คลิกแผงเควสเพื่อเดิน/สู้ตามเควสแทน)
inline constexpr const char* QUEST_TRACKER_TEMPLATE = "quest_tracker_text";
// เครื่องหมายหน้าจอ Trial Dungeon / Dungeon ทดสอบสาย (มีแผงเควสเหมือนกัน แต่ "ต้องกดอัตโนมัติ" เพื่อสู้มอนสเตอร์เป็นเวฟ)
inline const std::vector<std::string> TRIAL_DUNGEON_TEMPLATES = {"trial_wave_dots", "trial_dungeon_title"};
// ปุ่ม "Dungeon ทดสอบ" ในหน้า Build Master — เข้า Trial Dungeon ได้ครั้งเดียวต่อบัญชี (บันทึกใน state: trial_entered_ids)
inline constexpr const char* BUILD_DUNGEON_TEST_TEMPLATE = "build_dungeon_test";
// บอร์ดเควส (Quest Board): การ์ดกิจกรรม "บอร์ดเควส" + หน้าเปลี่ยนผ่าน + ปุ่มเริ่มงานมอบหมาย
inline constexpr const char* BOARD_ACTIVITY_TEMPLATE = "board_quest_activity";  // การ์ดในหน้า กิจกรรม (sidecar มี click_offset ชี้ปุ่ม "ไป")
inline constexpr const char* BOARD_TITLE_TEMPLATE = "board_title";             // หัวข้อ "บอร์ดเควส" ด้านซ้ายบนของหน้าบอร์ด
inline constexpr const char* BOARD_START_TEMPLATE = "board_start_button";      // ปุ่ม "เริ่มงานมอบหมาย"
inline constexpr const char* BOARD_CONFIRM_TEMPLATE = "board_confirm_btn";     // ปุ่มยืนยันสีน้ำเงินในกล่อง "เริ่มงานมอบหมาย" (ต้องกดก่อน popup_close)
inline constexpr const char* QUEST_BOARD_ASSIGNED_LABEL_TEMPLATE = "quest_board_assigned_label";  // ข้อความ "[งานมอบหมาย]" สีเขียวที่แผง/list ด้านซ้าย
// Brave Trials (Pet bond trial): ปุ่มเริ่มด่าน / หน้าจัดทีม Pet / ช่องว่างสำหรับส่ง Pet ลงสนาม
inline constexpr const char* BRAVE_TRIAL_TITLE_TEMPLATE = "brave_trial_title";          // หัวข้อ "Brave Trials" หน้าเลือกด่าน
inline constexpr const char* BRAVE_TRIAL_START_TEMPLATE = "brave_trial_start";          // ปุ่ม "เริ่มต่อสู้" หน้าเลือกด่าน
inline constexpr const char* BRAVE_TRIAL_CHALLENGE_TEMPLATE = "brave_trial_challenge";  // ปุ่ม "เริ่มท้าทาย" หน้าจัดทีม
inline constexpr const char* BRAVE_FIGHT_LABEL = "brave_fight_label";                   // ข้อความ "การต่อสู้" (white_text) บนปุ่มในสนามตอนยังไม่เริ่มไฟต์
inline constexpr const char* BRAVE_DEFEAT_EXIT_TEMPLATE = "brave_defeat_exit";          // ปุ่ม "ออก" หน้าจอ DEFEAT ของ Brave Trials
inline constexpr const char* BRAVE_VICTORY_EXIT_TEMPLATE = "brave_victory_exit";        // ปุ่ม "ออกจาก Dungeon" หน้าจอ VICTORY ของ Brave Trials
inline constexpr const char* DEATH_SAVEPOINT_TEMPLATE = "death_savepoint_btn";          // ข้อความ "กลับไปยังจุดบันทึก" บนหน้าจอตาย -> คลิกกลับจุดเซฟ
inline constexpr const char* PET_SLOT_EMPTY_TEMPLATE = "pet_slot_empty";                // เครื่องหมาย + ในช่องตำแหน่งที่ยังไม่มี Pet
inline constexpr std::array<int, 2> PET_LIST_ENTRY_POINT = {85, 225};                    // รายการ Pet ฝั่งซ้าย (แตะเพื่อส่งลงสนาม)
// Dungeon ทดสอบสาย (Build Master): หน้า "[Dung บททดสอบสาย]" ต้องกดปุ่มโจมตีมุมขวาล่างเอง (คลิกแผงเควสไม่ทำให้สู้)
// ใช้ข้อความบรรทัดภารกิจ "กำจัดมอนสเตอร์เวฟที่" เพราะหัวข้อ "[Dung บททดสอบสาย]" เลื่อน/ถูกมาสก์บังได้
inline constexpr const char* DUNGEON_TEST_QUEST_TEMPLATE = "dungeon_test_quest";  // ข้อความ "กำจัดมอนสเตอร์เวฟที่" บนแผงเควสซ้ายบน
inline constexpr const char* ATTACK_BTN_TEMPLATE = "attack_btn";                  // ปุ่มโจมตีปกติ (รูปดาบ) มุมขวาล่าง
inline constexpr std::array<int, 2> ATTACK_BTN_FALLBACK_POINT = {1113, 823};      // ตำแหน่งจริงของปุ่มโจมตี (ถ้าหา template ไม่เจอ)
inline constexpr std::array<int, 2> BACK_ARROW_POINT = {65, 45};                  // ลูกศรย้อนกลับมุมซ้ายบน (ใช้กับหลายหน้า)
// toast "ไม่สามารถดำเนินการในสถานะปัจจุบันได้" ตอนติดสถานะพาหนะ/เลื่อน (เควสบทกวีนิรันดร์ที่ Lutie) -> กดปุ่มกระโดด/ลงจากพาหนะ
inline constexpr const char* TOAST_CANNOT_NOW_TEMPLATE = "toast_cannot_now";
inline constexpr std::array<int, 2> VEHICLE_DISMOUNT_POINT = {1090, 555};  // ปุ่ม "กระโดด"/ลงจากพาหนะ ข้างปุ่มโจมตี
inline constexpr const char* GENERIC_BACK_ARROW_TEMPLATE = "generic_back_arrow";  // ลูกศรย้อนกลับมุมซ้ายบน (สำหรับหน้าที่ไม่มี handler เช่น Insert Card)
inline constexpr const char* INVENTORY_TITLE_TEMPLATE = "inventory_title";        // หัวข้อ "เป๋า" (ช่องเก็บของ) มุมซ้ายบน — ไว้ปิดหน้าด้วยปุ่มย้อนกลับ
inline constexpr const char* MAP_TITLE_TEMPLATE = "map_title";                    // หัวข้อ "แผนที่" (แผนที่โลก) มุมซ้ายบน — ไว้ปิดหน้าด้วยปุ่มย้อนกลับ
// หน้าเควส: ปิดการติดตามเควสแนวทางเล่น/ไกด์ที่มองเห็นบนจอ (ไม่เลื่อน/ไม่สไวป์หา)
//   quest_page_title         = หัวข้อ "เควส" มุมซ้ายบนของหน้าเควส
//   quest_howto_label        = ข้อความ "แนวทางการเล่น" ในรายการเควส (แท็บการเดินทาง)
//   quest_travel_tab_active  = แท็บ "การเดินทาง" ตอนถูกเลือกอยู่
//   quest_guide_tab_active   = แท็บ "ไกด์" ตอนถูกเลือกอยู่
//   quest_hud_guide_label    = ข้อความ "[ไกด์]" บนแผงเควสหน้าเกม (ใช้เป็นตัวกระตุ้นให้เปิดหน้าเควส)
//   quest_track_on           = ไอคอนตาเขียว (ยังเปิดติดตามอยู่) -> คลิกเพื่อปิดเป็นตาแดง
inline constexpr const char* QUEST_PAGE_TITLE_TEMPLATE = "quest_page_title";
inline constexpr const char* QUEST_HOWTO_LABEL_TEMPLATE = "quest_howto_label";
inline constexpr const char* QUEST_TRACK_ON_TEMPLATE = "quest_track_on";
inline constexpr const char* QUEST_TRAVEL_TAB_ACTIVE_TEMPLATE = "quest_travel_tab_active";
inline constexpr const char* QUEST_GUIDE_TAB_ACTIVE_TEMPLATE = "quest_guide_tab_active";
inline constexpr const char* QUEST_HUD_GUIDE_LABEL_TEMPLATE = "quest_hud_guide_label";
inline constexpr const char* QUEST_HUD_HOWTO_LABEL_TEMPLATE = "quest_hud_howto_label";
inline constexpr std::array<int, 2> QUEST_OPEN_BTN_POINT = {45, 240};   // ไอคอนเปิดหน้าเควสฝั่งซ้ายบน (ในหน้าเกม)
inline constexpr std::array<int, 2> QUEST_TRAVEL_TAB_POINT = {143, 132};  // แท็บ "การเดินทาง" ฝั่งซ้ายของหน้าเควส
inline constexpr std::array<int, 2> QUEST_GUIDE_TAB_POINT = {118, 229};   // แท็บ "ไกด์" ฝั่งซ้ายของหน้าเควส
// เควส "[การเดินทาง]วันอันแสนธรรมดา - ภาคต้น" ขั้น "เอาชนะทหาร (0/1) ลองขัดขืนดู":
// ต้องเปิดกระเป๋า -> แท็บ Gear -> แตะธนู "เคปซิโบว์" -> กด "แทนที่" เพื่อสวม -> ปิดกระเป๋า -> กดปุ่มสกิลเอง (ไม่ใช้ auto battle)
inline constexpr const char* RESIST_SOLDIER_QUEST_TEMPLATE = "quest_resist_soldier";        // ข้อความ "ลองขัดขืนดู" บนแผงเควส (white_text)
inline constexpr const char* INVENTORY_OPEN_BTN_TEMPLATE = "inventory_open_btn";            // ไอคอนกระเป๋าทรงหน้ายิ้มมุมขวาบน (ในเกม)
inline constexpr const char* INVENTORY_BOW_TEMPLATE = "inventory_bow_kepchi";               // ไอเทม "เคปซิโบว์" ในแท็บ Gear
inline constexpr const char* INVENTORY_EQUIP_REPLACE_TEMPLATE = "inventory_equip_replace";  // ปุ่ม "แทนที่" ในหน้ารายละเอียดไอเทม
inline constexpr const char* INVENTORY_BOW_EQUIPPED_TEMPLATE = "inventory_bow_equipped";    // ช่องอาวุธซ้ายที่สวมธนูอยู่แล้ว
inline constexpr double RESIST_BOW_MIN_SCORE = 0.94;          // ไอคอนธนูตอนยังไม่ถูกเลือก (~0.97); ตอนเลือกแล้วขอบเหลืองทำให้เหลือ ~0.88-0.91
inline constexpr double RESIST_REPLACE_MIN_SCORE = 0.95;      // ปุ่ม "แทนที่" ตอนป็อปอัปยังแอนิเมชันคะแนนจะต่ำ (~0.5-0.85) และกดไม่ติด
inline constexpr double RESIST_POPUP_SETTLE_SEC = 1.5;        // หลังแตะไอคอนธนู ต้องรอให้ป็อปอัปเริ่มนิ่งก่อนกด "แทนที่"
inline constexpr double RESIST_BOW_RETRY_SEC = 5.0;           // กันแตะไอคอนธนูซ้ำระหว่างรอป็อปอัปเปิด (จุดเดียวกันจะไปโดนเมนูอัปเกรด)
inline constexpr double RESIST_REPLACE_RETRY_SEC = 2.5;       // กันกด "แทนที่" ซ้ำระหว่างรอเกมสวมอุปกรณ์/ปิดป็อปอัป
inline constexpr std::array<int, 2> INVENTORY_GEAR_TAB_POINT = {1492, 270};         // แท็บ "Gear" ด้านขวาของกระเป๋า
inline constexpr std::array<int, 2> INVENTORY_OPEN_FALLBACK_POINT = {1465, 240};    // ปุ่มกระเป๋ามุมขวาบน (ถ้าหา template ไม่เจอ)
inline constexpr std::array<int, 2> RESIST_SKILL_BTN_POINT = {1447, 712};           // ปุ่มสกิลใหญ่รูปธนูมุมขวาล่าง (กดใช้สกิลเอง)
// ป็อปอัป "เลือก 1 เอฟเฟกต์" (การ์ดเอฟเฟกต์อาชีพ + ปุ่มยืนยัน)
//   effect_confirm_disabled = ปุ่มยืนยันสีเทา (ยังไม่ได้เลือกการ์ด) -> ต้องแตะการ์ดก่อน
//   effect_confirm_enabled  = ปุ่มยืนยันสีน้ำเงิน (เลือกการ์ดแล้ว) -> แตะยืนยันได้เลย
inline constexpr const char* EFFECT_CONFIRM_DISABLED_TEMPLATE = "effect_confirm_disabled";
inline constexpr const char* EFFECT_CONFIRM_ENABLED_TEMPLATE = "effect_confirm_enabled";
inline constexpr const char* EFFECT_CONFIRM_LABEL_TEMPLATE = "effect_confirm_label";  // ข้อความ "ยืนยัน" บนปุ่ม (white_text) — ใช้ตรวจจับว่าหน้าเลือกเอฟเฟกต์เปิดอยู่แม้ปุ่มเป็นสีเทา
inline constexpr std::array<int, 2> EFFECT_CARD_POINT = {800, 430};
// หน้าจอ "ข้อมูลตัวละคร > อัปแต้มคุณสมบัติ" (เควส [Class]อัปเกรด Stats)
inline constexpr const char* STATS_SCREEN_TEMPLATE = "stats_screen_title";
inline constexpr const char* STATS_CHECKBOX_OFF_TEMPLATE = "stats_checkbox_off";
inline constexpr const char* STATS_CHECKBOX_ON_TEMPLATE = "stats_checkbox_on";
inline constexpr const char* STATS_APPLY_TEMPLATE = "stats_apply_all";
inline constexpr std::array<int, 2> STATS_BACK_POINT = {65, 45};
// ตัวเลือกในบทสนทนาที่เป็นปุ่มด้านขวา (ไม่มีปุ่มข้าม/ลูกศรให้กด) — เรียงตามลำดับที่อยากให้เลือก
//   choice_ready = "พร้อมแล้ว" (ตอบรับไป Prontera ต่อ)
inline const std::vector<std::string> DIALOGUE_CHOICE_TEMPLATES = {
    "choice_ready",
    "choice_ask_eden",
    "choice_bard_confirm",  // Aiello ถามยืนยันเปลี่ยนเป็น Bard: "เจตจำนงของฉันแน่วแน่!" (ต้องมาก่อน choice_aiello_yes)
    "choice_aiello_yes",    // ข้อสอบ Bard ของ Aiello: "Bard Class จำกัดเพศหรือไม่?" -> มี
    "choice_aiello_yes_selected",  // ตัวเลือก "มี" ตอนถูก highlight (เมาส์ของ MuMu วางค้างอยู่เหนือตัวเลือก)
};
// ตัวเลือกที่ถือว่า "ยืนยันเปลี่ยน Class 2 (Bard) ขั้นสุดท้าย" -> หลังกลับเข้าหน้าเกมปกติจะถือว่าเปลี่ยนเสร็จ แล้วสลับบัญชีถัดไป
inline constexpr const char* CLASS2_FINAL_CONFIRM_TEMPLATE = "choice_bard_confirm";
// ---------- หน้า title / login / เลือกตัวละคร (สำหรับ login list + สลับ id หลังเปลี่ยน Class 2 เสร็จ) ----------
inline constexpr const char* TITLE_TAP_TEMPLATE = "title_tap_text";            // ข้อความ "แตะหน้าจอ" หน้า title (white_text)
inline constexpr const char* TITLE_ACCOUNT_TEMPLATE = "title_account_btn";     // ไอคอน "บัญชี" มุมขวาบนหน้า title
inline constexpr const char* ACCOUNT_SWITCH_TEMPLATE = "account_switch_btn";   // ปุ่ม "เปลี่ยนบัญชี" ในแผงบัญชี
inline constexpr const char* LOGIN_WINDOW_TEMPLATE = "login_window_title";     // หัวข้อ "โปรดเลือกช่องทางล็อกอิน"
inline constexpr const char* CHAR_SELECT_TITLE_TEMPLATE = "char_select_title"; // หัวข้อ "เลือกตัวละคร"
inline constexpr const char* CHAR_CONTINUE_TEMPLATE = "char_continue_btn";     // ปุ่ม "ผจญภัยต่อ"
inline constexpr const char* CHAR_CREATE_TITLE_TEMPLATE = "char_create_title"; // หัวข้อ "สร้างตัวละคร" (บัญชีใหม่ที่ยังไม่มีตัวละคร)
inline constexpr const char* CHAR_START_TEMPLATE = "char_start_btn";           // ปุ่ม "เริ่มผจญภัย" หลังสร้างตัวละครเสร็จ
inline constexpr std::array<int, 2> TITLE_CENTER_POINT = {800, 660};           // จุดแตะหน้า title เพื่อไปหน้าเลือกตัวละคร
// ตรวจว่าตัวละครเป็น Bard อยู่แล้วหรือไม่ (หน้า "ข้อมูลตัวละคร" -> ป้ายอาชีพมุมขวาบน)
inline constexpr std::array<int, 2> CHAR_INFO_OPEN_POINT = {80, 80};            // รูปโปรไฟล์ตัวละครมุมซ้ายบน (ในเกม) -> เปิดหน้า "ข้อมูลตัวละคร"
inline constexpr const char* CLASS_BARD_BADGE_TEMPLATE = "class_bard_badge";   // ป้ายอาชีพ "Bard" ในหน้า "ข้อมูลตัวละคร"
// เซิร์ฟเวอร์เป้าหมายอ่านจาก config.json (server_name / server_tabs) เช่น "Stormy Knight"
// หน้า title: template ชื่อเซิร์ฟเวอร์ใช้เป็นทางลัดสำหรับค่าเริ่มต้น + OCR อ่านชื่อเซิร์ฟเวอร์จริงได้ทุกชื่อ
inline constexpr const char* SERVER_TITLE_TEMPLATE = "server_stormy_knight";  // ข้อความ "Stormy Knight" หน้า title (white_text, ทางลัดเมื่อ server_name เป็น Stormy Knight)
inline constexpr std::array<int, 4> SERVER_TITLE_OCR_CROP = {620, 500, 1050, 610};  // กรอบชื่อเซิร์ฟเวอร์กลางหน้าจอ title (1600x900) สำหรับ OCR
inline constexpr std::array<int, 2> SERVER_SWITCH_ICON_POINT = {922, 551};  // ปุ่มลูกศรสลับเซิร์ฟเวอร์ข้างชื่อเซิร์ฟเวอร์หน้า title (เปิดหน้าต่างเลือกเซิร์ฟเวอร์)
inline constexpr const char* SERVER_SELECT_TITLE_TEMPLATE = "server_select_title";  // หัวข้อ "เลือกเซิร์ฟเวอร์" ของหน้าต่างเลือกเซิร์ฟเวอร์
inline constexpr std::array<int, 2> SERVER_SELECT_CLOSE_POINT = {1443, 94};  // ปุ่ม X ปิดหน้าต่างเลือกเซิร์ฟเวอร์
inline constexpr std::array<int, 5> SERVER_SELECT_LIST_SWIPE = {900, 690, 900, 300, 500};       // ปัดรายการเซิร์ฟเวอร์ขึ้นเพื่อเลื่อนดูการ์ดแถวถัดไป
inline constexpr std::array<int, 5> SERVER_SELECT_LIST_SCROLL_TOP = {900, 300, 900, 700, 400};  // ปัดลงเพื่อเลื่อนรายการกลับด้านบนก่อนอ่าน OCR
inline const std::vector<std::string> SERVER_SELECT_TAB_NAMES = {"Prontera", "Morroc", "Geffen"};  // แท็บภาษาอังกฤษ (อ่านด้วย OCR ได้) — ตำแหน่งแท็บเลื่อนได้ตามจำนวนแท็บ
// ปุ่มเปิดเมนู ≡ มุมขวาบนในเกม (template menu_open_btn) — ใช้เปิดเมนูเพื่อไปตั้งค่า -> กลับสู่หน้าล็อกอิน
inline constexpr std::array<int, 2> MENU_OPEN_BTN_FALLBACK_POINT = {1547, 237};
inline constexpr const char* MENU_SETTINGS_BTN_TEMPLATE = "menu_settings_btn";  // ปุ่ม "ตั้งค่า" มุมขวาล่างในแผงเมนู ≡
inline constexpr const char* SETTINGS_BACK_LOGIN_ROW_TEMPLATE = "settings_back_login_row";  // แถว "กลับสู่หน้าล็อกอิน" + ปุ่ม "ไป" ในหน้าตั้งค่า
inline constexpr const char* LOGOUT_CONFIRM_BTN_TEMPLATE = "logout_confirm_btn";  // ปุ่ม "ยืนยัน" ในกล่องยืนยันออกจากเกมกลับหน้าล็อกอิน
// โหมดกล้องถ่ายรูป (เควสที่ต้องกดถ่ายรูป): หน้าโหมดกล้อง -> กดชัตเตอร์มุมขวาล่าง -> ภาพตัวอย่าง -> ปิด (X) -> ย้อนกลับออกจากกล้อง
inline constexpr const char* CAMERA_MODE_TITLE = "camera_mode_title";   // หัว "กล้อง" + ลูกศรย้อนกลับ มุมซ้ายบนของโหมดกล้อง
inline constexpr const char* PHOTO_SHUTTER_BTN = "photo_shutter_btn";    // ปุ่มชัตเตอร์ (รูปกล้อง) มุมขวาล่าง
inline constexpr const char* PHOTO_PREVIEW_CLOSE = "photo_preview_close";  // ปุ่ม X ปิดภาพตัวอย่างหลังถ่ายรูป
inline constexpr std::array<int, 2> CAMERA_BACK_POINT = {58, 46};       // ลูกศรย้อนกลับออกจากโหมดกล้อง
// เกมจิ๊กซอว์ (เควส "ปะติดปะต่อคำสั่งรับสมัคร"): หน้าหนังสือเกมจิ๊กซอว์ -> ลากสลับช่อง 1<->9 แล้ว 2<->8 (ตัวต่อชุดนี้สุ่มแบบเดิมทุกครั้ง)
inline constexpr const char* JIGSAW_TITLE_TEMPLATE = "jigsaw_title";            // หัวข้อ "เกมจิ๊กซอว์" บนหน้าหนังสือ
inline constexpr const char* JIGSAW_TITLE_LEFT_TEMPLATE = "jigsaw_title_left";  // เฉพาะคำว่า "เกม" ด้านซ้าย (ยังเห็นได้แม้มีป็อปอัป/ตัวละครบังหัวข้อด้านขวา)
struct JigsawSwap {
  std::array<int, 2> from;
  std::array<int, 2> to;
};
inline const std::vector<JigsawSwap> JIGSAW_SWAPS = {
    {{{866, 258}}, {{1240, 636}}},  // (ช่อง1 -> ช่อง9)
    {{{1052, 258}}, {{1052, 636}}},  // (ช่อง2 -> ช่อง8)
};
inline constexpr int JIGSAW_SWIPE_MS = 700;
inline constexpr std::array<int, 2> JIGSAW_CLOSE_POINT = {1532, 70};  // ปุ่มกากบาทชมพูมุมขวาบน (ปิดหนังสือ ถ้ายังไม่ปิดเองหลังแก้เสร็จ)
// หน้า Forge (เควส Build Master "Forge Gear 1 ชิ้น" — เปิดขึ้นเองหลังจบด่าน/เลเวลถึง):
//   เปิด Wishlist -> เลือกการ์ดสกิลพิเศษแรก -> ปิด Wishlist -> กด Forge -> กด "แทนที่" -> กดย้อนกลับออกจากหน้า Forge
inline constexpr const char* FORGE_TITLE_TEMPLATE = "forge_title";                   // หัว "Forge" มุมซ้ายบน
inline constexpr const char* FORGE_WISHLIST_BTN = "forge_wishlist_btn";              // ปุ่ม Wishlist (ยังไม่ได้เลือกสกิล)
inline constexpr const char* FORGE_WISHLIST_SELECTED = "forge_wishlist_selected";    // ไอคอนสกิลสีม่วงในช่อง Wishlist (เลือกแล้ว)
inline constexpr const char* FORGE_POPUP_TITLE = "forge_popup_title";                // หัวป็อปอัป Wishlist (ribbon สีส้ม)
inline constexpr const char* FORGE_POPUP_CHECKED = "forge_popup_checked";            // เครื่องหมายถูกสีเขียวบนการ์ดสกิลที่เลือกแล้ว
inline constexpr const char* FORGE_RESULT_REPLACE = "forge_result_replace";          // ปุ่ม "แทนที่" ในหน้าผลลัพธ์ "สร้างสำเร็จ"
inline constexpr std::array<int, 2> FORGE_WISHLIST_POINT = {1458, 226};
inline constexpr std::array<int, 2> FORGE_CARD1_POINT = {975, 270};
inline constexpr std::array<int, 2> FORGE_POPUP_CLOSE_POINT = {1430, 232};
inline constexpr std::array<int, 2> FORGE_GO_POINT = {1088, 737};
inline constexpr std::array<int, 2> FORGE_BACK_POINT = {65, 45};
// หน้า Wish (สุ่ม Pet — เควส "Pet แสนพิเศษ: ได้รับ Pet 1 ตัว"):
//   กด "ฟรี อธิษฐาน 1 ครั้ง" -> ป็อปอัป Wishlist Pet (เลือก Pet ที่ปรารถนา 2 ตัว) -> ปิดป็อปอัป -> กดฟรีอีกครั้ง -> กด "รับ" -> ออกจากหน้า Wish
inline constexpr const char* WISH_TITLE_TEMPLATE = "wish_title";               // หัวข้อ "Wish" มุมซ้ายบน
inline constexpr const char* WISH_FREE_BTN_TEMPLATE = "wish_free_btn";          // ปุ่มสีน้ำเงิน "ฟรี อธิษฐาน 1 ครั้ง"
inline constexpr const char* WISHLIST_POPUP_TEMPLATE = "wishlist_popup_title";  // หัว "Wishlist Pet" ของป็อปอัปเลือก Pet
inline constexpr const char* WISH_RECEIVE_TEMPLATE = "wish_receive_btn";        // ปุ่ม "รับ" หลังสุ่มได้ Pet
inline constexpr const char* WISH_RESULT_CLAIM_TEMPLATE = "wish_result_claim";  // ปุ่ม "รับ" ในหน้าผลลัพธ์ (ใช้กับทั้ง 1 ครั้ง และ x10)
inline constexpr const char* WISH_X10_BTN_TEMPLATE = "wish_x10_btn";            // ปุ่มสีส้ม "x10 อธิษฐาน 10 ครั้ง" (เควสอธิษฐาน 10 ครั้ง)
inline const std::vector<std::array<int, 2>> WISH_PET_POINTS = {
    {1165, 305},  // การ์ด Sohee
    {770, 450},   // การ์ด Garm Baby
};
inline constexpr std::array<int, 2> WISH_POPUP_CLOSE_POINT = {200, 700};  // แตะพื้นที่ว่างเพื่อปิดป็อปอัป Wishlist
// ปุ่มเปิดเมนู Pet -> แท็บ "อธิษฐาน" (ทางเข้า Wish จากหน้าเกม: ≡ -> Pet -> อธิษฐาน)
inline constexpr const char* MENU_OPEN_BTN_TEMPLATE = "menu_open_btn";  // ปุ่มเมนู ≡ มุมขวาบนของหน้าเกม
inline constexpr const char* MENU_PET_BTN_TEMPLATE = "menu_pet_btn";    // การ์ด "Pet" ในเมนูหลัก
inline constexpr const char* PET_PRAY_TAB_TEMPLATE = "pet_pray_tab";    // ปุ่ม "อธิษฐาน" มุมซ้ายล่างของหน้า Pet
// เมนู Pet (เควส "Pet แสนพิเศษ: อัปเลเวล Pet (1/20)"):
//   ภาพรวม -> การ์ด Lunatic (440,295) -> รายละเอียด (พัฒนา) -> กด "อัปเกรด" -> หน้าตัวอย่างอัปเกรด -> กดปุ่ม "อัปเกรด" (1320,845)
//   -> อนิเมชัน (คลิกพื้นที่ว่าง/คลิกแผงเควสปิด) -> กลับหน้ารายละเอียด -> ย้อนกลับ -> ออกจากเมนู Pet
inline constexpr const char* PET_TITLE_TEMPLATE = "pet_title";                         // หัว "Pet" มุมซ้ายบนของเมนู Pet
inline constexpr const char* PET_OVERVIEW_ACTIVE_TEMPLATE = "pet_overview_tab_active";  // แท็บ "ภาพรวม" ตอนถูกเลือก (สีเหลืองอ่อน)
inline constexpr const char* PET_DETAIL_UPGRADE_TEMPLATE = "pet_detail_upgrade_btn";    // ปุ่ม "อัปเกรด" ขวาบนในหน้ารายละเอียด Pet (พัฒนา)
inline constexpr const char* PET_UPGRADE_TITLE_TEMPLATE = "pet_upgrade_title";          // หัว "อัปเกรด" หน้าตัวอย่างการอัปเกรด
inline constexpr const char* PET_UPGRADE_PREVIEW_TEMPLATE = "pet_upgrade_preview_btn";  // ปุ่ม "อัปเกรด" สีฟ้าในหน้าตัวอย่าง (มุมขวาล่าง)
inline constexpr std::array<int, 2> PET_CARD_LUNATIC_POINT = {440, 295};                // การ์ด Lunatic ใบแรกในแท็บภาพรวม
inline constexpr std::array<int, 2> PET_OVERVIEW_TAB_POINT = {150, 162};                // ปุ่มแท็บ "ภาพรวม" ฝั่งซ้าย
inline constexpr std::array<int, 2> LOGIN_USER_POINT = {565, 325};       // ช่องบัญชีในหน้าล็อกอิน
inline constexpr std::array<int, 2> LOGIN_PASS_POINT = {565, 445};       // ช่องรหัสผ่าน
inline constexpr std::array<int, 2> LOGIN_SUBMIT_POINT = {565, 605};     // ปุ่ม "ล็อกอิน"
inline constexpr std::array<int, 2> LOGIN_CLOSE_POINT = {1402, 120};     // ปุ่ม X ปิดหน้าล็อกอิน
inline constexpr std::array<int, 2> ACCOUNT_PANEL_CLOSE_POINT = {930, 45};  // ปุ่ม X ปิดแผงบัญชี

}  // namespace hail_hydra
