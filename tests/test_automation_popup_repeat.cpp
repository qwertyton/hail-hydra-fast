// Port of tests/test_popup_repeat.py

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "fake_bot.h"

#include <opencv2/core.hpp>

namespace {

using namespace hail_hydra;

struct PopupFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeDevice device;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  std::unique_ptr<RagnarokBot> bot;

  PopupFixture() {
    cfg.delay_min = 0.0;
    cfg.delay_max = 0.0;
    device.cfg = &cfg;
  }

  void make() {
    bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
    bot->sleep_human_override = [] {};
    bot->popup_templates.clear();
  }
};

}  // namespace

TEST_CASE("automation popup repeat: same spot match is suppressed after limit") {
  PopupFixture f;
  const Match match{"tutorial_hand_skill_menu", 0.75, 954, 366, 94, 85};
  f.vision.matches["tutorial_hand_skill_menu"] = match;
  f.make();
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  for (int i = 0; i < POPUP_REPEAT_LIMIT; ++i) {
    CHECK(f.bot->handle_popups(screen).has_value());
  }
  CHECK(f.device.taps.size() == static_cast<size_t>(POPUP_REPEAT_LIMIT));

  // ครั้งถัดไปที่ยังจับได้จุดเดิมแต่หน้าจอไม่เปลี่ยน -> ต้องข้าม ไม่คลิกซ้ำ
  CHECK_FALSE(f.bot->handle_popups(screen).has_value());
  CHECK_FALSE(f.bot->handle_popups(screen).has_value());
  CHECK(f.device.taps.size() == static_cast<size_t>(POPUP_REPEAT_LIMIT));
}

TEST_CASE("automation popup repeat: suppression resets when template disappears") {
  PopupFixture f;
  const Match match{"tutorial_hand_skill_menu", 0.75, 954, 366, 94, 85};
  f.vision.matches["tutorial_hand_skill_menu"] = match;
  f.make();
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  for (int i = 0; i < POPUP_REPEAT_LIMIT + 1; ++i) {
    f.bot->handle_popups(screen);
  }
  CHECK(f.device.taps.size() == static_cast<size_t>(POPUP_REPEAT_LIMIT));

  f.vision.matches["tutorial_hand_skill_menu"] = std::nullopt;
  CHECK_FALSE(f.bot->handle_popups(screen).has_value());

  // กลับมาโผล่อีกครั้ง -> ต้องคลิกได้ใหม่ตามปกติ
  f.vision.matches["tutorial_hand_skill_menu"] = match;
  CHECK(f.bot->handle_popups(screen).has_value());
  CHECK(f.device.taps.size() == static_cast<size_t>(POPUP_REPEAT_LIMIT + 1));
}

TEST_CASE("automation popup repeat: other popup is still clicked while one is suppressed") {
  PopupFixture f;
  const Match match{"tutorial_hand_skill_menu", 0.75, 954, 366, 94, 85};
  const Match close{"popup_close", 0.95, 1400, 60, 60, 60};
  f.vision.matches["tutorial_hand_skill_menu"] = match;
  f.vision.matches["popup_close"] = close;
  f.make();
  f.bot->popup_templates = {"popup_close"};
  f.bot->_popup_repeat_name = "tutorial_hand_skill_menu";
  f.bot->_popup_repeat_pos = std::make_pair(match.x, match.y);
  f.bot->_popup_repeat_count = POPUP_REPEAT_LIMIT + 1;
  f.bot->_popup_repeat_warned = true;
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  auto res = f.bot->handle_popups(screen);
  REQUIRE(res.has_value());
  CHECK(res->name == "popup_close");
  CHECK(f.device.taps.size() == 1);
}
