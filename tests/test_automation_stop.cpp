// Port of tests/test_stop.py

#include <doctest/doctest.h>

#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "fake_bot.h"

#include <chrono>
#include <memory>
#include <thread>

namespace {

using namespace hail_hydra;

struct StopFixture {
  testbot::ScopedAppRoot root;
  Config cfg;
  testbot::FakeDevice device;
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  std::unique_ptr<RagnarokBot> bot;

  explicit StopFixture(double delay, double scale) {
    cfg.delay_min = delay;
    cfg.delay_max = delay;
    cfg.sleep_scale = scale;
    device.cfg = &cfg;
    bot = std::make_unique<RagnarokBot>(device, vision, ocr, cfg, log, 12345);
  }
};

}  // namespace

TEST_CASE("automation stop: request_stop interrupts sleep_human quickly") {
  StopFixture f(5.0, 1.0);
  f.bot->running.store(true);
  std::thread timer([&bot = *f.bot] {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    bot.request_stop();
  });
  const auto start = std::chrono::steady_clock::now();
  f.bot->sleep_human();  // normally sleeps 5s
  const double elapsed =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  timer.join();
  CHECK(elapsed < 1.0);
  CHECK_FALSE(f.bot->running.load());
  CHECK(f.bot->_stop_requested.load());
}

TEST_CASE("automation stop: sleep_human respects zero delay") {
  StopFixture f(0.0, 1.0);
  const auto start = std::chrono::steady_clock::now();
  f.bot->sleep_human();
  const double elapsed =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  CHECK(elapsed < 0.2);
}

TEST_CASE("automation stop: run_loop does not start when stop requested before start") {
  StopFixture f(0.0, 1.0);
  f.bot->running.store(false);
  f.bot->request_stop();
  // ต้อง return ทันทีโดยไม่แตะ device/task
  f.bot->run_loop("quest");
  CHECK_FALSE(f.bot->running.load());
  CHECK(f.device.screenshot_calls == 0);
  CHECK(f.device.taps.empty());
}
