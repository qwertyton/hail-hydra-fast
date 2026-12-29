// Replay-style / handler-order / OCR tests for the automation engine.

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "core/state.h"
#include "fake_bot.h"

#include <opencv2/core.hpp>

#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace hail_hydra;

}  // namespace

TEST_CASE("automation engine: task_quest checks handlers in SPEC order") {
  testbot::ScopedAppRoot root;
  update_state(Json::object({{"current_index", 0}, {"current_id", "acc1"}}));
  Config cfg;
  cfg.sleep_scale = 0.0;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  device.screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  RagnarokBot* raw = bot.get();
  device.on_tap = [raw](int, int) { raw->request_stop(); };

  // farm mode was removed; only quest is accepted.
  CHECK_THROWS_AS(bot->run_loop("farm"), std::invalid_argument);

  bot->run_loop("quest");

  REQUIRE(device.taps.size() == 1);
  CHECK(device.taps[0].first >= cfg.quest_click_point[0] - 6);
  CHECK(device.taps[0].first <= cfg.quest_click_point[0] + 6);
  CHECK(device.taps[0].second >= cfg.quest_click_point[1] - 4);
  CHECK(device.taps[0].second <= cfg.quest_click_point[1] + 4);

  // First vision query performed by each handler must appear in SPEC §3.4 order.
  const std::vector<std::pair<std::string, std::string>> expected = {
      {"exists", "auto_label_on"},           // _check_stuck
      {"exists", "trial_wave_dots"},         // in_trial_dungeon
      {"exists", "death_savepoint_btn"},     // handle_death_screen
      {"exists", "interrupt_prompt"},        // handle_interrupt_prompt
      {"exists", "class_confirm_yes"},       // handle_class_choice
      {"exists", "board_confirm_btn"},       // handle_board_confirm
      {"exists", "quest_page_title"},        // handle_quest_guide_hud/tracking
      {"exists", "item_quantity_confirm_btn"},  // handle_popups
      {"exists", "jigsaw_title"},            // handle_jigsaw
      {"exists", "quest_resist_soldier"},    // handle_resist_soldier
      {"exists", "map_title"},               // handle_inventory_close
      {"exists", "stats_screen_title"},      // handle_class_check
      {"exists", "quiz_vultures_eye"},       // handle_quiz
      {"exists", "skill_menu_title"},        // handle_skill_menu
      {"exists", "stats_screen_title"},      // handle_stats_screen
      {"exists", "effect_confirm_label"},    // handle_effect_select
      {"exists", "forge_title"},             // handle_forge
      {"exists", "wish_receive_btn"},        // handle_wish
      {"exists", "pet_title"},               // handle_pet_menu
      {"exists", "photo_preview_close"},     // handle_photo_mode
      {"exists", "board_title"},             // handle_board_quest
      {"exists", "build_dungeon_test"},      // handle_dungeon_entry
      {"exists", "pet_slot_empty"},          // handle_brave_trial
      {"exists", "brave_cancel_label"},      // handle_auto_battle
      {"exists", "dungeon_test_quest"},      // handle_dungeon_test
      {"exists", "server_select_title"},     // handle_login_flow
      {"exists", "choice_ready"},            // handle_dialogue_choice
      {"find", "dialogue_next"},             // handle_dialogue
      {"exists", "interact_icon"},           // handle_interact
      {"exists", "toast_cannot_now"},        // handle_vehicle_state
      {"exists", "generic_back_arrow"},      // handle_generic_back
  };
  size_t pos = 0;
  for (const auto& probe : expected) {
    bool found = false;
    while (pos < vision.queries.size()) {
      const auto& q = vision.queries[pos];
      ++pos;
      if (q.first == probe.first && q.second == probe.second) {
        found = true;
        break;
      }
    }
    INFO("expected query after previous: " << probe.first << ":" << probe.second);
    CHECK(found);
  }
}

TEST_CASE("automation engine: main loop death screen precedes interrupt prompt") {
  testbot::ScopedAppRoot root;
  update_state(Json::object({{"current_index", 0}, {"current_id", "acc1"}}));
  Config cfg;
  cfg.sleep_scale = 0.0;
  cfg.stuck_timeout = 0.0;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  device.screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  testbot::FakeVision vision;
  const Match death{DEATH_SAVEPOINT_TEMPLATE, 0.9, 100, 200, 80, 20};
  const Match intr{INTERRUPT_PROMPT_TEMPLATE, 0.9, 900, 400, 100, 40};
  vision.matches[DEATH_SAVEPOINT_TEMPLATE] = death;
  vision.matches[INTERRUPT_PROMPT_TEMPLATE] = intr;
  testbot::FakeOcr ocr;
  Logger log;
  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  bot->sleep_human_override = [] {};

  bot->run_loop("quest", 1);

  REQUIRE(device.taps.size() == 1);
  CHECK(device.taps[0] == death.center());
}

TEST_CASE("automation engine: burst loop checks interrupt before death") {
  testbot::ScopedAppRoot root;
  update_state(Json::object({{"current_index", 0}, {"current_id", "acc1"}}));
  Config cfg;
  cfg.sleep_scale = 0.0;
  cfg.stuck_timeout = 0.0;
  cfg.quest_click_interval = 1.0;
  cfg.check_interval = 0.05;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  cv::Mat main_screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  cv::Mat burst_screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  burst_screen.at<cv::Vec3b>(0, 0)[0] = 1;
  device.screens = {main_screen, burst_screen};
  const Match death{DEATH_SAVEPOINT_TEMPLATE, 0.9, 100, 200, 80, 20};
  const Match intr{INTERRUPT_PROMPT_TEMPLATE, 0.9, 700, 300, 100, 40};
  testbot::FakeVision vision;
  vision.matches[DEATH_SAVEPOINT_TEMPLATE] = death;
  vision.matches[INTERRUPT_PROMPT_TEMPLATE] = intr;
  vision.find_fn = [&](const cv::Mat& sc, const std::string& name, std::optional<double>,
                       std::optional<BotRegion>) -> std::optional<Match> {
    if (sc.empty() || sc.rows < 1 || sc.cols < 1) return std::nullopt;
    // Only the second (burst) screen has the marker pixel set.
    if (sc.at<cv::Vec3b>(0, 0)[0] == 0) return std::nullopt;
    if (name == INTERRUPT_PROMPT_TEMPLATE) return intr;
    if (name == DEATH_SAVEPOINT_TEMPLATE) return death;
    return std::nullopt;
  };
  testbot::FakeOcr ocr;
  Logger log;
  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  bot->sleep_human_override = [] {};
  bot->sleep_plain_override = [](double) {};
  RagnarokBot* raw = bot.get();
  device.on_tap = [raw, &device](int, int) {
    if (device.taps.size() >= 2) raw->request_stop();
  };

  bot->run_loop("quest");

  REQUIRE(device.taps.size() == 2);
  // First tap is the quest panel click (with jitter); second is the interrupt prompt in the burst loop.
  CHECK(device.taps[0].first >= cfg.quest_click_point[0] - 6);
  CHECK(device.taps[0].first <= cfg.quest_click_point[0] + 6);
  CHECK(device.taps[1] == intr.center());
}

TEST_CASE("automation OCR: line matching and server selection") {
  testbot::ScopedAppRoot root;
  Config cfg;
  cfg.sleep_scale = 0.0;
  cfg.stuck_timeout = 0.0;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  device.screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  testbot::FakeVision vision;
  const Match modal{SERVER_SELECT_TITLE_TEMPLATE, 0.9, 100, 100, 140, 40};
  vision.matches[SERVER_SELECT_TITLE_TEMPLATE] = modal;
  testbot::FakeOcr ocr;
  int ocr_calls = 0;
  ocr.on_recognize = [&](const cv::Mat&) {
    ++ocr_calls;
    if (ocr_calls == 1) {
      return std::vector<OcrLine>{
          OcrLine{"Prontera", 100, 300, 80, 20},
          OcrLine{"Morroc", 100, 340, 60, 20},
      };
    }
    return std::vector<OcrLine>{OcrLine{"Stormy Knight", 700, 500, 200, 30}};
  };
  Logger log;
  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  bot->sleep_human_override = [] {};
  bot->sleep_plain_override = [](double) {};

  const OcrLine target_line{"Stormy Knight", 0, 0, 0, 0};
  CHECK(bot->_ocr_line_matches(target_line, "stormy knight"));
  CHECK_FALSE(bot->_ocr_line_matches(OcrLine{"", 0, 0, 0, 0}, "Stormy Knight"));
  CHECK(bot->_ocr_find_line({target_line}, "Stormy Knight").has_value());
  CHECK_FALSE(bot->_ocr_find_line({target_line}, "Stormy Knight", 400).has_value());

  bot->_select_target_server();

  REQUIRE(device.taps.size() == 2);
  // Tab "Prontera" center (140,310) with tap_at jitter.
  CHECK(std::abs(device.taps[0].first - 140) <= 4);
  CHECK(std::abs(device.taps[0].second - 310) <= 3);
  // Server card center (800,515) with tap_at jitter.
  CHECK(std::abs(device.taps[1].first - 800) <= 4);
  CHECK(std::abs(device.taps[1].second - 515) <= 3);
  REQUIRE_FALSE(device.swipes.empty());
  CHECK(device.swipes[0].x1 == 900);
  CHECK(device.swipes[0].y1 == 300);
  CHECK(device.swipes[0].x2 == 900);
  CHECK(device.swipes[0].y2 == 700);
  CHECK(device.swipes[0].duration_ms == 400);
}
