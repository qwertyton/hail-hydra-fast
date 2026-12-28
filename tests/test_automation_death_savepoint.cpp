// Port of tests/test_death_savepoint.py

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/imgio.h"
#include "core/logging.h"
#include "fake_bot.h"
#include "vision/vision.h"

#include <opencv2/core.hpp>

namespace {

using namespace hail_hydra;

struct DeathFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeDevice device;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  std::unique_ptr<RagnarokBot> bot;

  DeathFixture() {
    cfg.delay_min = 0.0;
    cfg.delay_max = 0.0;
    cfg.sleep_scale = 0.0;
    device.cfg = &cfg;
  }
};

}  // namespace

TEST_CASE("automation death savepoint: clicks savepoint button when dead") {
  DeathFixture f;
  const Match match{DEATH_SAVEPOINT_TEMPLATE, 0.90, 1182, 817, 160, 28};
  f.vision.matches[DEATH_SAVEPOINT_TEMPLATE] = match;
  f.bot = std::make_unique<RagnarokBot>(f.device, f.vision, f.ocr, f.cfg, f.log, 12345);
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK(f.bot->handle_death_screen(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(f.device.taps[0] == match.center());
}

TEST_CASE("automation death savepoint: returns false when not dead") {
  DeathFixture f;
  f.vision.matches[DEATH_SAVEPOINT_TEMPLATE] = std::nullopt;
  f.bot = std::make_unique<RagnarokBot>(f.device, f.vision, f.ocr, f.cfg, f.log, 12345);
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK_FALSE(f.bot->handle_death_screen(screen));
  CHECK(f.device.taps.empty());
}

TEST_CASE("automation death savepoint: template is white_text and matches its region") {
  Vision vis(testbot::dist_templates(), 0.82);
  REQUIRE(vis.exists(DEATH_SAVEPOINT_TEMPLATE));
  const TemplateInfo& tpl = vis.load(DEATH_SAVEPOINT_TEMPLATE);
  CHECK(tpl.mode == "white_text");

  // วางมาสก์ตัวอักษรลงบนจอจำลองที่ตำแหน่งจริง -> ต้อง match ได้ใน region ที่ตั้งไว้
  cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  const int x = 1182;
  const int y = 817;
  const cv::Mat mask = tpl.img;
  cv::Mat roi = screen(cv::Rect(x, y, mask.cols, mask.rows));
  roi.setTo(cv::Scalar(255, 255, 255), mask);
  auto found = vis.find(screen, DEATH_SAVEPOINT_TEMPLATE);
  REQUIRE(found.has_value());
  CHECK(found->x == x);
  CHECK(found->y == y);
}
