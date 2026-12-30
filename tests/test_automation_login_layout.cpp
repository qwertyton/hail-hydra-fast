// Login layout detection: fields/button/X are found from the screenshot so
// machines with different login UI scale/position still get tapped correctly.

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "core/state.h"
#include "core/time_util.h"
#include "fake_bot.h"

#include <opencv2/imgproc.hpp>

#include <cmath>
#include <fstream>
#include <iterator>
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

void write_text(const std::filesystem::path& p, const std::string& text) {
  std::filesystem::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string read_text(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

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

TEST_CASE("login return confirms logout instead of closing it as popup_close") {
  LoginFixture f;
  f.vision.matches[LOGOUT_CONFIRM_BTN_TEMPLATE] =
      Match{LOGOUT_CONFIRM_BTN_TEMPLATE, 0.99, 842, 604, 306, 87};
  f.vision.matches["popup_close"] = Match{"popup_close", 0.99, 1160, 190, 48, 48};
  f.make();
  f.bot->_switch_phase = "goto_login";
  const cv::Mat screen = cv::Mat(900, 1600, CV_8UC3, cv::Scalar(10, 20, 30));

  REQUIRE(f.bot->handle_return_to_login(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(f.device.taps[0] == std::make_pair(995, 647));
}

TEST_CASE("login layout: return_to_login closes Life Jobs screen with back arrow") {
  LoginFixture f;
  f.vision.matches[GENERIC_BACK_ARROW_TEMPLATE] =
      Match{GENERIC_BACK_ARROW_TEMPLATE, 0.97, 34, 20, 63, 55};
  f.make();
  f.bot->_switch_phase = "goto_login";
  const cv::Mat screen = cv::Mat(900, 1600, CV_8UC3, cv::Scalar(10, 20, 30));

  REQUIRE(f.bot->handle_return_to_login(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(f.device.taps[0] == std::make_pair(65, 47));
}

TEST_CASE("harvest login uses Harvest accounts/state isolated from Quest") {
  testbot::ScopedAppRoot root;
  const auto harvest_dir = root.tmp.path / "modes" / "harvest";
  std::filesystem::create_directories(harvest_dir);
  write_text(harvest_dir / "accounts.txt", "harv_id,harv_pass\nnext_id,next_pass\n");
  write_text(harvest_dir / "state.json",
             R"({"current_index":0,"current_id":"harv_id","switch_phase":null})");
  write_text(root.tmp.path / "accounts.txt", "quest_id,quest_pass\n");
  write_text(root.tmp.path / "state.json",
             R"({"current_index":0,"current_id":"quest_id","last_screen":"in_game"})");

  Config cfg;
  cfg.sleep_scale = 0.0;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;

  cv::Mat title(900, 1600, CV_8UC3, cv::Scalar(1, 0, 0));
  cv::Mat account(900, 1600, CV_8UC3, cv::Scalar(2, 0, 0));
  cv::Mat login = draw_login_screen(1600, 900, 370, 310, 480, 86);
  login.at<cv::Vec3b>(0, 0) = cv::Vec3b(3, 0, 0);
  cv::Mat chars(900, 1600, CV_8UC3, cv::Scalar(4, 0, 0));
  device.screens = {title, account, login, chars};

  for (const char* n : {TITLE_ACCOUNT_TEMPLATE, ACCOUNT_SWITCH_TEMPLATE,
                        CHAR_CONTINUE_TEMPLATE}) {
    vision.matches[n] = std::nullopt;
  }
  vision.find_fn = [](const cv::Mat& screen, const std::string& name,
                      std::optional<double>, std::optional<BotRegion>)
      -> std::optional<Match> {
    if (screen.empty() || screen.type() != CV_8UC3) return std::nullopt;
    const int marker = screen.at<cv::Vec3b>(0, 0)[0];
    const bool match =
        (marker == 1 && name == TITLE_ACCOUNT_TEMPLATE) ||
        (marker == 2 && name == ACCOUNT_SWITCH_TEMPLATE) ||
        (marker == 4 && name == CHAR_CONTINUE_TEMPLATE);
    if (!match) return std::nullopt;
    return Match{name, 0.95, 100, 100, 60, 24};
  };

  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  bot->sleep_human_override = [] {};
  bot->sleep_plain_override = [](double) {};
  bot->set_storage_paths(harvest_dir / "state.json", harvest_dir);

  std::string error;
  REQUIRE(bot->task_login({}, &error));
  CHECK(error.empty());
  CHECK(device.input_texts == std::vector<std::string>{"harv_id", "harv_pass"});

  Json harvest_state = load_state(harvest_dir / "state.json");
  CHECK(harvest_state["current_id"] == "harv_id");
  CHECK(harvest_state["last_screen"] == "in_game");
  CHECK(harvest_state["switch_phase"].is_null());

  // Vitality exhausted -> mark current account done, then switch to next Harvest account.
  bot->mark_current_account_done("harvest_done");
  harvest_state = load_state(harvest_dir / "state.json");
  CHECK(harvest_state["done_ids"] == Json::array({"harv_id"}));
  CHECK(harvest_state["last_screen"] == "harvest_done");
  REQUIRE(bot->start_account_switch(std::nullopt, "harvest_vitality"));
  harvest_state = load_state(harvest_dir / "state.json");
  CHECK(harvest_state["current_index"] == 1);
  CHECK(harvest_state["current_id"] == "next_id");
  CHECK(harvest_state["switch_phase"] == "goto_login");
  device.input_texts.clear();
  device.screens = {title, account, login, chars};
  REQUIRE(bot->task_login({}, &error));
  CHECK(device.input_texts == std::vector<std::string>{"next_id", "next_pass"});
  harvest_state = load_state(harvest_dir / "state.json");
  CHECK(harvest_state["current_index"] == 1);
  CHECK(harvest_state["current_id"] == "next_id");
  CHECK(harvest_state["last_screen"] == "in_game");
  CHECK(harvest_state["switch_phase"].is_null());
  bot->mark_current_account_done("harvest_done");
  harvest_state = load_state(harvest_dir / "state.json");
  CHECK(harvest_state["done_ids"] == Json::array({"harv_id", "next_id"}));

  const Json quest_state = load_state(root.tmp.path / "state.json");
  CHECK(quest_state["current_id"] == "quest_id");
  CHECK(read_text(root.tmp.path / "accounts.txt") == "quest_id,quest_pass\n");
}

TEST_CASE("harvest login requires Harvest accounts and skips when already in game") {
  testbot::ScopedAppRoot root;
  const auto harvest_dir = root.tmp.path / "modes" / "harvest";
  std::filesystem::create_directories(harvest_dir);
  write_text(root.tmp.path / "accounts.txt", "quest_id,quest_pass\n");

  Config cfg;
  cfg.sleep_scale = 0.0;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  bot->sleep_human_override = [] {};
  bot->sleep_plain_override = [](double) {};
  bot->set_storage_paths(harvest_dir / "state.json", harvest_dir);

  // In-game screen: no login handling, no Harvest account file required.
  device.screen = cv::Mat(900, 1600, CV_8UC3, cv::Scalar(10, 0, 0));
  CHECK(bot->task_login());
  CHECK(device.taps.empty());

  // Login screen with only Quest accounts must fail instead of using Quest's.
  vision.matches[TITLE_ACCOUNT_TEMPLATE] =
      Match{TITLE_ACCOUNT_TEMPLATE, 0.95, 100, 100, 60, 24};
  device.screen = cv::Mat(900, 1600, CV_8UC3, cv::Scalar(1, 0, 0));
  std::string error;
  CHECK_FALSE(bot->task_login({}, &error));
  CHECK_FALSE(error.empty());
  CHECK(device.taps.empty());
  CHECK(device.input_texts.empty());
}

TEST_CASE("harvest login reset state starts again from account #1 even when in game") {
  testbot::ScopedAppRoot root;
  const auto harvest_dir = root.tmp.path / "modes" / "harvest";
  std::filesystem::create_directories(harvest_dir);
  write_text(harvest_dir / "accounts.txt", "first_id,first_pass\nsecond_id,second_pass\n");

  Config cfg;
  cfg.sleep_scale = 0.0;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;

  cv::Mat title(900, 1600, CV_8UC3, cv::Scalar(1, 0, 0));
  cv::Mat account(900, 1600, CV_8UC3, cv::Scalar(2, 0, 0));
  cv::Mat login = draw_login_screen(1600, 900, 370, 310, 480, 86);
  login.at<cv::Vec3b>(0, 0) = cv::Vec3b(3, 0, 0);
  cv::Mat chars(900, 1600, CV_8UC3, cv::Scalar(4, 0, 0));
  device.screens = {title, account, login, chars};
  for (const char* n : {TITLE_ACCOUNT_TEMPLATE, ACCOUNT_SWITCH_TEMPLATE,
                        CHAR_CONTINUE_TEMPLATE}) {
    vision.matches[n] = std::nullopt;
  }
  vision.find_fn = [](const cv::Mat& screen, const std::string& name,
                      std::optional<double>, std::optional<BotRegion>)
      -> std::optional<Match> {
    if (screen.empty() || screen.type() != CV_8UC3) return std::nullopt;
    const int marker = screen.at<cv::Vec3b>(0, 0)[0];
    const bool match =
        (marker == 1 && name == TITLE_ACCOUNT_TEMPLATE) ||
        (marker == 2 && name == ACCOUNT_SWITCH_TEMPLATE) ||
        (marker == 4 && name == CHAR_CONTINUE_TEMPLATE);
    if (!match) return std::nullopt;
    return Match{name, 0.95, 100, 100, 60, 24};
  };

  auto bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  bot->sleep_human_override = [] {};
  bot->sleep_plain_override = [](double) {};
  bot->set_storage_paths(harvest_dir / "state.json", harvest_dir);

  std::string error;
  REQUIRE(bot->task_login({}, &error));
  CHECK(error.empty());
  CHECK(device.input_texts == std::vector<std::string>{"first_id", "first_pass"});
  const Json st = load_state(harvest_dir / "state.json");
  CHECK(st["current_index"] == 0);
  CHECK(st["current_id"] == "first_id");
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

