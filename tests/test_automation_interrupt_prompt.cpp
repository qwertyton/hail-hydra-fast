// Port of tests/test_interrupt_prompt.py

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

struct InterruptFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeDevice device;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  std::unique_ptr<RagnarokBot> bot;

  InterruptFixture() {
    cfg.delay_min = 0.0;
    cfg.delay_max = 0.0;
    cfg.sleep_scale = 0.0;
    device.cfg = &cfg;
  }
};

}  // namespace

TEST_CASE("automation interrupt prompt: template is white_text and matches its region") {
  Vision vis(testbot::dist_templates(), 0.82);
  REQUIRE(vis.exists(INTERRUPT_PROMPT_TEMPLATE));
  const TemplateInfo& tpl = vis.load(INTERRUPT_PROMPT_TEMPLATE);
  CHECK(tpl.mode == "white_text");

  cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  const int x = 949;
  const int y = 482;
  const cv::Mat mask = tpl.img;
  cv::Mat roi = screen(cv::Rect(x, y, mask.cols, mask.rows));
  roi.setTo(cv::Scalar(255, 255, 255), mask);
  auto found = vis.find(screen, INTERRUPT_PROMPT_TEMPLATE);
  REQUIRE(found.has_value());
  CHECK(found->x == x);
  CHECK(found->y == y);
  CHECK(found->score >= 0.99);
}

TEST_CASE("automation interrupt prompt: clicks interrupt prompt with offset") {
  InterruptFixture f;
  const Match match{INTERRUPT_PROMPT_TEMPLATE, 0.90, 949, 482, 87, 25};
  f.vision.matches[INTERRUPT_PROMPT_TEMPLATE] = match;
  f.vision.click_offsets[INTERRUPT_PROMPT_TEMPLATE] = {21, 13};
  f.bot = std::make_unique<RagnarokBot>(f.device, f.vision, f.ocr, f.cfg, f.log, 12345);
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK(f.bot->handle_interrupt_prompt(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(f.device.taps[0] == std::make_pair(949 + 21, 482 + 13));
}

TEST_CASE("automation interrupt prompt: returns false when not visible") {
  InterruptFixture f;
  const Match match{INTERRUPT_PROMPT_TEMPLATE, 0.90, 949, 482, 87, 25};
  f.vision.matches[INTERRUPT_PROMPT_TEMPLATE] = std::nullopt;
  f.vision.matches[INTERACT_TEMPLATE] = match;
  f.bot = std::make_unique<RagnarokBot>(f.device, f.vision, f.ocr, f.cfg, f.log, 12345);
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK_FALSE(f.bot->handle_interrupt_prompt(screen));
  CHECK(f.device.taps.empty());
}

TEST_CASE("automation interrupt prompt: old interact pill still clicks center") {
  InterruptFixture f;
  const Match pill{INTERACT_TEMPLATE, 0.85, 1000, 500, 26, 60};
  f.vision.matches[INTERRUPT_PROMPT_TEMPLATE] = std::nullopt;
  f.vision.matches[INTERACT_TEMPLATE] = pill;
  f.bot = std::make_unique<RagnarokBot>(f.device, f.vision, f.ocr, f.cfg, f.log, 12345);
  const cv::Mat screen = cv::Mat::zeros(900, 1600, CV_8UC3);

  CHECK(f.bot->handle_interact(screen));
  REQUIRE(f.device.taps.size() == 1);
  CHECK(f.device.taps[0] == pill.center());
}
