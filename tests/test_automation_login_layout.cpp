// Login layout detection: fields/button/X are found from the screenshot so
// machines with different login UI scale/position still get tapped correctly.

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "core/time_util.h"
#include "fake_bot.h"

#include <opencv2/imgproc.hpp>

#include <cmath>
#include <memory>

namespace {

using namespace hail_hydra;

struct LoginFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeDevice device;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  std::unique_ptr<RagnarokBot> bot;

  LoginFixture() {
    cfg.sleep_scale = 0.0;
    device.cfg = &cfg;
  }

  void make() {
    bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
    bot->sleep_human_override = [] {};
    bot->sleep_plain_override = [](double) {};
  }
};

cv::Mat draw_login_screen(int w, int h, int fx, int fy, int fw, int fh) {
  cv::Mat screen(h, w, CV_8UC3, cv::Scalar(40, 50, 60));
  cv::rectangle(screen, cv::Point(fx, fy), cv::Point(fx + fw, fy + fh),
                cv::Scalar(255, 255, 255), cv::FILLED);
  cv::rectangle(screen, cv::Point(fx, fy + static_cast<int>(fh * 1.25)),
                cv::Point(fx + fw, fy + static_cast<int>(fh * 1.25) + fh),
                cv::Scalar(255, 255, 255), cv::FILLED);
  cv::rectangle(screen, cv::Point(fx, fy + static_cast<int>(fh * 3.0)),
                cv::Point(fx + fw, fy + static_cast<int>(fh * 3.0) + fh),
                cv::Scalar(216, 119, 97), cv::FILLED);
  return screen;
}

}  // namespace

TEST_CASE("login layout: detects fields/button without login_window_title template") {
  LoginFixture f;
  f.make();
  const cv::Mat screen = draw_login_screen(1600, 900, 370, 310, 480, 86);
  f.bot->_switch_phase = "goto_login";
  f.bot->_login_target = Account{"", "tester", "secret", ""};

  REQUIRE(f.bot->handle_login_flow(screen));
  REQUIRE(f.device.taps.size() == 3);
  CHECK(std::abs(f.device.taps[0].first - 610) <= 6);
  CHECK(std::abs(f.device.taps[0].second - 353) <= 6);
  CHECK(std::abs(f.device.taps[1].first - 610) <= 6);
  CHECK(std::abs(f.device.taps[1].second - 460) <= 6);
  CHECK(std::abs(f.device.taps[2].first - 610) <= 6);
  CHECK(std::abs(f.device.taps[2].second - 611) <= 6);
  CHECK(f.device.input_texts == std::vector<std::string>{"tester", "secret"});

  // ระหว่างรอเกมประมวลผลล็อกอิน ต้องไม่เคลียร์ช่อง/กดล็อกอินซ้ำ
  f.bot->_login_submit_guard_until = now_sec() + 12.0;
  REQUIRE(f.bot->handle_login_flow(screen));
  CHECK(f.device.taps.size() == 3);
  CHECK(f.device.input_texts.size() == 2);
}

TEST_CASE("login layout: works with a different scaled/shifted dialog") {
  LoginFixture f;
  f.make();
  // Larger dialog layout (like another UI scale): fields at x=258..868.
  const cv::Mat screen = draw_login_screen(1600, 900, 258, 265, 610, 118);
  f.bot->_switch_phase = "goto_login";
  f.bot->_login_target = Account{"", "tester", "secret", ""};

  REQUIRE(f.bot->handle_login_flow(screen));
  REQUIRE(f.device.taps.size() == 3);
  CHECK(std::abs(f.device.taps[0].first - 563) <= 6);
  CHECK(std::abs(f.device.taps[0].second - 324) <= 6);
  CHECK(std::abs(f.device.taps[1].first - 563) <= 6);
  CHECK(std::abs(f.device.taps[1].second - 472) <= 6);
  CHECK(std::abs(f.device.taps[2].first - 563) <= 6);
  CHECK(std::abs(f.device.taps[2].second - 678) <= 6);
}

TEST_CASE("login layout: char select can be detected from continue button fallback") {
  LoginFixture f;
  f.vision.matches[CHAR_CONTINUE_TEMPLATE] =
      Match{CHAR_CONTINUE_TEMPLATE, 0.92, 1268, 766, 288, 86};
  f.make();
  f.bot->_switch_phase = "after_login";
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  REQUIRE(f.bot->handle_login_flow(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(std::abs(f.device.taps[0].first - 1412) <= 4);
  CHECK(std::abs(f.device.taps[0].second - 809) <= 3);
}

TEST_CASE("login layout: handle_return_to_login does not stall on login dialog without template") {
  LoginFixture f;
  f.make();
  f.bot->_switch_phase = "goto_login";
  const cv::Mat screen = draw_login_screen(1600, 900, 370, 310, 480, 86);

  // ต้องปล่อยให้ handle_login_flow ทำงานต่อ (ไม่ sleep ค้างใน handle_return_to_login)
  CHECK_FALSE(f.bot->handle_return_to_login(screen));
  CHECK(f.device.taps.empty());
}

TEST_CASE("login layout: char select can continue via char_continue_btn fallback") {
  LoginFixture f;
  f.vision.matches[CHAR_CONTINUE_TEMPLATE] =
      Match{CHAR_CONTINUE_TEMPLATE, 0.92, 1268, 766, 288, 86};
  f.make();
  f.bot->_switch_phase = "goto_login";
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK_FALSE(f.bot->handle_return_to_login(screen));
}

TEST_CASE("login layout: falls back to 1600x900 points when template-only screen") {
  LoginFixture f;
  f.vision.matches[LOGIN_WINDOW_TEMPLATE] =
      Match{LOGIN_WINDOW_TEMPLATE, 0.95, 380, 185, 572, 93};
  f.make();
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  f.bot->_switch_phase = "goto_login";
  f.bot->_login_target = Account{"", "tester", "secret", ""};

  REQUIRE(f.bot->handle_login_flow(screen));
  REQUIRE(f.device.taps.size() == 3);
  CHECK(std::abs(f.device.taps[0].first - LOGIN_USER_POINT[0]) <= 6);
  CHECK(std::abs(f.device.taps[0].second - LOGIN_USER_POINT[1]) <= 6);
  CHECK(std::abs(f.device.taps[1].first - LOGIN_PASS_POINT[0]) <= 6);
  CHECK(std::abs(f.device.taps[1].second - LOGIN_PASS_POINT[1]) <= 6);
  CHECK(std::abs(f.device.taps[2].first - LOGIN_SUBMIT_POINT[0]) <= 6);
  CHECK(std::abs(f.device.taps[2].second - LOGIN_SUBMIT_POINT[1]) <= 6);
}

