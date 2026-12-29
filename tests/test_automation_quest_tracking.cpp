// Quest tracking handlers: in the Journey tab only the "ทางการเล่น" row may
// be untracked. Other Journey/Class quests (e.g. "[Class]อัปเกรด Stats",
// "เดินทาง]Pet แสนพิเศษ") must be left untouched.

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "fake_bot.h"

#include <opencv2/core.hpp>

#include <cmath>
#include <memory>

namespace {

using namespace hail_hydra;

struct QuestTrackingFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeDevice device;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  std::unique_ptr<RagnarokBot> bot;

  QuestTrackingFixture() {
    cfg.sleep_scale = 0.0;
    device.cfg = &cfg;
    vision.matches[QUEST_PAGE_TITLE_TEMPLATE] =
        Match{QUEST_PAGE_TITLE_TEMPLATE, 0.99, 60, 20, 85, 40};
    vision.matches[QUEST_TRAVEL_TAB_ACTIVE_TEMPLATE] =
        Match{QUEST_TRAVEL_TAB_ACTIVE_TEMPLATE, 0.99, 70, 116, 148, 32};
  }

  void make() {
    bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
    bot->sleep_human_override = [] {};
    bot->sleep_plain_override = [](double) {};
  }
};

}  // namespace

TEST_CASE("quest tracking: Journey tab leaves [Class]/other tracked rows untouched") {
  QuestTrackingFixture f;
  // Tracked eye on a non-"ทางการเล่น" row (e.g. "[Class]อัปเกรด Stats"), no howto label.
  f.vision.matches[QUEST_TRACK_ON_TEMPLATE] =
      Match{QUEST_TRACK_ON_TEMPLATE, 0.95, 650, 130, 56, 46};
  f.make();
  f.bot->_quest_guide_checked = true;
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK_FALSE(f.bot->handle_quest_guide_tracking(screen));
  CHECK(f.device.taps.empty());
}

TEST_CASE("quest tracking: Journey tab still untracks the 'ทางการเล่น' row") {
  QuestTrackingFixture f;
  f.vision.matches[QUEST_HOWTO_LABEL_TEMPLATE] =
      Match{QUEST_HOWTO_LABEL_TEMPLATE, 0.96, 350, 219, 134, 35};
  // Green eye near the "ทางการเล่น" row (inside its row search region).
  f.vision.matches[QUEST_TRACK_ON_TEMPLATE] =
      Match{QUEST_TRACK_ON_TEMPLATE, 0.95, 640, 210, 56, 46};
  f.make();
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  REQUIRE(f.bot->handle_quest_guide_tracking(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(std::abs(f.device.taps[0].first - 417) <= 2);
  CHECK(std::abs(f.device.taps[0].second - 236) <= 2);
  CHECK(f.bot->_quest_pending_detail);

  // After selecting the row, the detail panel shows the green tracking eye.
  f.vision.matches[QUEST_TRACK_ON_TEMPLATE] =
      Match{QUEST_TRACK_ON_TEMPLATE, 0.95, 1480, 120, 56, 46};
  f.bot->_quest_guard_until = 0.0;

  REQUIRE(f.bot->handle_quest_guide_tracking(screen));
  REQUIRE(f.device.taps.size() == 2);
  CHECK(f.device.taps[1] == std::make_pair(1508, 143));
  CHECK_FALSE(f.bot->_quest_pending_detail);
}

TEST_CASE("quest tracking: Guide tab tracks and untracks a visible [ไกด์] row") {
  QuestTrackingFixture f;
  f.vision.matches[QUEST_GUIDE_TAB_ACTIVE_TEMPLATE] =
      Match{QUEST_GUIDE_TAB_ACTIVE_TEMPLATE, 0.91, 92, 212, 52, 34};
  f.vision.matches[QUEST_TRAVEL_TAB_ACTIVE_TEMPLATE] = std::nullopt;
  f.vision.matches[QUEST_TRACK_ON_TEMPLATE] =
      Match{QUEST_TRACK_ON_TEMPLATE, 0.95, 616, 131, 56, 46};
  f.make();
  f.bot->_quest_assigned_checked = true;
  f.bot->_quest_travel_checked = true;
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  REQUIRE(f.bot->handle_quest_guide_tracking(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(std::abs(f.device.taps[0].first - 430) <= 4);
  CHECK(std::abs(f.device.taps[0].second - 154) <= 3);
  CHECK(f.bot->_quest_pending_detail);
}

TEST_CASE("quest tracking: Journey tab does not touch tracked [Class] row above howto row") {
  QuestTrackingFixture f;
  f.vision.matches[QUEST_HOWTO_LABEL_TEMPLATE] =
      Match{QUEST_HOWTO_LABEL_TEMPLATE, 0.96, 350, 219, 134, 35};
  // Tracked eye belongs to the [Class] row above; howto row itself is untracked.
  f.vision.matches[QUEST_TRACK_ON_TEMPLATE] =
      Match{QUEST_TRACK_ON_TEMPLATE, 0.95, 650, 130, 56, 46};
  f.make();
  f.bot->_quest_guide_checked = true;
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK_FALSE(f.bot->handle_quest_guide_tracking(screen));
  CHECK(f.device.taps.empty());
}
