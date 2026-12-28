// Port of tests/test_resist_soldier.py

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "core/time_util.h"
#include "fake_bot.h"

#include <opencv2/core.hpp>

#include <cmath>
#include <memory>
#include <vector>

namespace {

using namespace hail_hydra;

struct ResistFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeOcr ocr;
  Logger log;

  Match inv_title{INVENTORY_TITLE_TEMPLATE, 0.99, 25, 18, 190, 62};
  Match quest{RESIST_SOLDIER_QUEST_TEMPLATE, 0.99, 88, 288, 94, 24};
  Match bow_plain{INVENTORY_BOW_TEMPLATE, 0.97, 1123, 214, 88, 90};
  Match bow_selected{INVENTORY_BOW_TEMPLATE, 0.89, 1123, 214, 88, 90};
  Match replace{INVENTORY_EQUIP_REPLACE_TEMPLATE, 1.00, 975, 130, 200, 62};
  Match equipped{INVENTORY_BOW_EQUIPPED_TEMPLATE, 1.00, 78, 436, 84, 86};

  ResistFixture() {
    cfg.delay_min = 0.0;
    cfg.delay_max = 0.0;
    cfg.sleep_scale = 0.0;
  }

  void fill(testbot::FakeVision& vision) {
    vision.matches[INVENTORY_TITLE_TEMPLATE] = inv_title;
    vision.matches[RESIST_SOLDIER_QUEST_TEMPLATE] = quest;
    vision.matches[INVENTORY_BOW_TEMPLATE] = bow_plain;
    vision.matches[INVENTORY_EQUIP_REPLACE_TEMPLATE] = std::nullopt;
    vision.matches[INVENTORY_BOW_EQUIPPED_TEMPLATE] = std::nullopt;
  }

  std::unique_ptr<RagnarokBot> make_bot(testbot::FakeDevice& device,
                                        testbot::FakeVision& vision) {
    auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
    bot->sleep_human_override = [] {};
    bot->_resist_active = true;
    bot->_resist_bow_ready = false;
    bot->_resist_miss = 0;
    bot->_resist_taps = 0;
    bot->_resist_bow_tap_at = 0.0;
    bot->_resist_replace_tap_at = 0.0;
    return bot;
  }
};

}  // namespace

TEST_CASE("automation resist soldier: waits for popup instead of retapping bow tile") {
  ResistFixture f;
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  testbot::FakeDevice device;
  device.cfg = &f.cfg;
  testbot::FakeVision vision;
  vision.filter_threshold = true;
  f.fill(vision);
  auto bot = f.make_bot(device, vision);

  // รอบแรก: แตะไอเทมธนูเพื่อเปิดรายละเอียด
  CHECK(bot->handle_resist_soldier(screen));
  CHECK(device.taps == std::vector<std::pair<int, int>>{f.bow_plain.center()});
  CHECK(bot->_resist_bow_tap_at > 0.0);
  bool bow_thr_seen = false;
  for (const auto& [name, thr] : vision.finds) {
    if (name == INVENTORY_BOW_TEMPLATE && thr.has_value() &&
        *thr == RESIST_BOW_MIN_SCORE) {
      bow_thr_seen = true;
    }
  }
  CHECK(bow_thr_seen);

  // ระหว่างรอป็อปอัปขึ้น: ไอเทมถูกเลือก (คะแนนลดลง) ต้องไม่แตะซ้ำ
  vision.matches[INVENTORY_BOW_TEMPLATE] = f.bow_selected;
  CHECK(bot->handle_resist_soldier(screen));
  CHECK(device.taps == std::vector<std::pair<int, int>>{f.bow_plain.center()});

  // ป็อปอัปนิ่งแล้ว -> กด "แทนที่" (ห้ามสลับแท็บ Gear)
  testbot::FakeDevice device2;
  device2.cfg = &f.cfg;
  testbot::FakeVision vision2;
  vision2.filter_threshold = true;
  f.fill(vision2);
  vision2.matches[INVENTORY_BOW_TEMPLATE] = f.bow_selected;
  vision2.matches[INVENTORY_EQUIP_REPLACE_TEMPLATE] = f.replace;
  auto bot2 = f.make_bot(device2, vision2);
  bot2->_resist_bow_tap_at = now_sec() - 4.0;
  CHECK(bot2->handle_resist_soldier(screen));
  CHECK(device2.taps == std::vector<std::pair<int, int>>{f.replace.center()});

  // หลังกด "แทนที่" แล้ว ยังไม่เห็นธนูสวมอยู่ -> ห้ามกดซ้ำทันที
  CHECK(bot2->handle_resist_soldier(screen));
  CHECK(device2.taps == std::vector<std::pair<int, int>>{f.replace.center()});

  // เกมสวมธนูให้แล้ว -> ปิดกระเป๋าด้วยลูกศรย้อนกลับ
  vision2.matches[INVENTORY_EQUIP_REPLACE_TEMPLATE] = std::nullopt;
  vision2.matches[INVENTORY_BOW_EQUIPPED_TEMPLATE] = f.equipped;
  CHECK(bot2->handle_resist_soldier(screen));
  CHECK(bot2->_resist_bow_ready);
  REQUIRE_FALSE(device2.taps.empty());
  const auto last = device2.taps.back();
  CHECK(std::abs(last.first - BACK_ARROW_POINT[0]) <= 5);
  CHECK(std::abs(last.second - BACK_ARROW_POINT[1]) <= 5);
}

TEST_CASE("automation resist soldier: replace requires stable button score") {
  ResistFixture f;
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  testbot::FakeDevice device;
  device.cfg = &f.cfg;
  testbot::FakeVision vision;
  vision.filter_threshold = true;
  f.fill(vision);
  vision.matches[INVENTORY_BOW_TEMPLATE] = f.bow_selected;
  const Match fading{INVENTORY_EQUIP_REPLACE_TEMPLATE, 0.85, 975, 130, 200, 62};
  vision.matches[INVENTORY_EQUIP_REPLACE_TEMPLATE] = fading;
  auto bot = f.make_bot(device, vision);
  bot->_resist_bow_tap_at = now_sec() - 4.0;

  CHECK(bot->handle_resist_soldier(screen));
  CHECK(device.taps.empty());
  CHECK(f.replace.center() !=
        std::make_pair(INVENTORY_GEAR_TAB_POINT[0], INVENTORY_GEAR_TAB_POINT[1]));
  CHECK(RESIST_REPLACE_MIN_SCORE >= 0.95);
}
