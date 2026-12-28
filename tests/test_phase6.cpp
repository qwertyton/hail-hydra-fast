// Phase 6 performance tuning tests: frame cache correctness, batch find_any
// determinism, preload thread-safety, legacy vs optimized parity and the
// optional foreground cache.

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "bot/engine.h"
#include "core/config.h"
#include "core/imgio.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "core/state.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "fake_bot.h"
#include "test_utils.h"
#include "vision/vision.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

fs::path fixture_templates() { return testutil::fixtures_dir() / "templates"; }
fs::path fixture_screenshots() { return testutil::fixtures_dir() / "screenshots"; }

cv::Mat load_screen(const std::string& name) {
  auto img = imread_unicode(fixture_screenshots() / path_from_utf8(name), cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  return *img;
}

bool same_match(const std::optional<Match>& a, const std::optional<Match>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  return a->name == b->name && a->score == b->score && a->x == b->x && a->y == b->y &&
         a->w == b->w && a->h == b->h;
}

}  // namespace

TEST_CASE("Phase 6: Vision frame cache is per-frame, param-keyed and invalidated") {
  const cv::Mat original = load_screen("evcap_5_08.png");

  Vision opt(fixture_templates(), 0.82, 0);  // auto (cache + parallel enabled)
  Vision legacy(fixture_templates(), 0.82, 1);  // legacy serial path

  // Same frame repeated query returns the identical Match.
  opt.set_frame(original);
  const auto first = opt.find(original, "menu_open_btn", 0.5);
  const auto second = opt.find(original, "menu_open_btn", 0.5);
  REQUIRE(first.has_value());
  CHECK(same_match(first, second));
  CHECK(same_match(first, legacy.find(original, "menu_open_btn", 0.5)));

  // Cache survives repeated calls on the same frame even if the buffer is
  // modified in place (proves the cache is actually used) ...
  cv::Mat mutable_screen = original.clone();
  opt.set_frame(mutable_screen);
  const auto hit1 = opt.find(mutable_screen, "menu_open_btn", 0.5);
  REQUIRE(hit1.has_value());
  mutable_screen.setTo(cv::Scalar(0, 0, 0));
  const auto hit_cached = opt.find(mutable_screen, "menu_open_btn", 0.5);
  REQUIRE(hit_cached.has_value());
  CHECK(same_match(hit1, hit_cached));

  // ... and is cleared when a new frame starts (explicit set_frame).
  opt.set_frame(mutable_screen);
  CHECK_FALSE(opt.find(mutable_screen, "menu_open_btn", 0.5).has_value());
  CHECK_FALSE(legacy.find(mutable_screen, "menu_open_btn", 0.5).has_value());

  // A different screen (new buffer) auto-invalidates without set_frame.
  Vision auto_frame(fixture_templates(), 0.82, 0);
  REQUIRE(auto_frame.find(original, "attack_btn", 0.5).has_value());
  cv::Mat blank(original.rows, original.cols, original.type(), cv::Scalar(0, 0, 0));
  CHECK_FALSE(auto_frame.find(blank, "attack_btn", 0.5).has_value());
  CHECK(auto_frame.find(original, "attack_btn", 0.5).has_value());

  // Cache key includes effective threshold: same frame, different threshold.
  Vision threshold_vision(fixture_templates(), 0.82, 0);
  threshold_vision.set_frame(original);
  CHECK(threshold_vision.find(original, "attack_btn", 0.70).has_value());
  CHECK_FALSE(threshold_vision.find(original, "attack_btn", 1.01).has_value());
  CHECK(threshold_vision.find(original, "attack_btn", 0.70).has_value());

  // Cache key includes region.
  CHECK(threshold_vision.find(original, "attack_btn", 0.5, Vision::Region{1040, 760, 1190, 890})
            .has_value());
  CHECK_FALSE(
      threshold_vision.find(original, "attack_btn", 0.5, Vision::Region{0, 0, 20, 20}).has_value());

  // Generated frame tokens advance on set_frame / clear_frame_cache.
  const std::size_t g1 = threshold_vision.frame_generation();
  threshold_vision.set_frame(original);
  const std::size_t g2 = threshold_vision.frame_generation();
  CHECK(g2 != g1);
  threshold_vision.clear_frame_cache();
  CHECK(threshold_vision.frame_generation() != g2);
}

TEST_CASE("Phase 6: Vision find_any order determinism (serial vs parallel)") {
  const cv::Mat screen = load_screen("evcap_5_08.png");
  Vision opt(fixture_templates(), 0.82, 0);
  Vision legacy(fixture_templates(), 0.82, 1);

  // Both templates match this screen; first name in the list must win.
  const auto a = opt.find_any(screen, {"menu_open_btn", "attack_btn", "popup_close"});
  REQUIRE(a.has_value());
  CHECK(a->name == "menu_open_btn");
  CHECK(same_match(a, legacy.find_any(screen, {"menu_open_btn", "attack_btn", "popup_close"})));

  const auto b = opt.find_any(screen, {"attack_btn", "popup_close", "menu_open_btn"});
  REQUIRE(b.has_value());
  CHECK(b->name == "attack_btn");
  CHECK(same_match(b, legacy.find_any(screen, {"attack_btn", "popup_close", "menu_open_btn"})));

  // Missing and non-matching templates are skipped in order.
  const auto c = opt.find_any(screen, {"does_not_exist", "auto_label_on", "popup_close"});
  REQUIRE(c.has_value());
  CHECK(c->name == "popup_close");
  CHECK(same_match(c, legacy.find_any(screen, {"does_not_exist", "auto_label_on", "popup_close"})));

  const auto none = opt.find_any(screen, {"does_not_exist", "auto_label_on"});
  CHECK_FALSE(none.has_value());
  CHECK_FALSE(legacy.find_any(screen, {"does_not_exist", "auto_label_on"}).has_value());

  // Repeat many times with reverse lists to make sure worker completion order
  // never changes the selected name/score.
  for (int round = 0; round < 25; ++round) {
    const std::vector<std::string> names = {"popup_close", "attack_btn", "menu_open_btn"};
    const auto par = opt.find_any(screen, names);
    const auto ser = legacy.find_any(screen, names);
    REQUIRE(par.has_value());
    REQUIRE(ser.has_value());
    CHECK(par->name == "popup_close");
    CHECK(same_match(par, ser));
  }

  // Explicit worker count > 1 behaves the same as auto.
  Vision two_threads(fixture_templates(), 0.82, 2);
  const auto m2 = two_threads.find_any(screen, {"attack_btn", "menu_open_btn"});
  REQUIRE(m2.has_value());
  CHECK(m2->name == "attack_btn");
  CHECK(same_match(m2, legacy.find_any(screen, {"attack_btn", "menu_open_btn"})));
}

TEST_CASE("Phase 6: Vision preload is thread-safe and does not change results") {
  const cv::Mat screen = load_screen("now3.png");
  Vision opt(fixture_templates(), 0.82, 0);
  Vision legacy(fixture_templates(), 0.82, 1);
  const auto names = opt.template_names();
  REQUIRE(names.size() >= 8);

  // Background preload concurrent with matching.
  for (int round = 0; round < 5; ++round) {
    opt.preload_async(names);
    opt.set_frame(screen);
    for (const auto& name : names) {
      const auto a = opt.find(screen, name, 0.0);
      const auto b = legacy.find(screen, name, 0.0);
      CHECK(same_match(a, b));
    }
    opt.preload_async(names);  // restarting while previous may be running is safe
    opt.wait_preload();
  }

  // Missing templates are silently skipped by preload, normal load still reports.
  opt.preload({"does_not_exist", "attack_btn"});
  CHECK_THROWS_AS(opt.load("does_not_exist"), std::runtime_error);
  CHECK_NOTHROW(opt.load("attack_btn"));

  // After clear_cache() templates reload cleanly.
  opt.clear_cache();
  const auto after_clear = opt.find(screen, "auto_label_on", 0.0);
  const auto ref = legacy.find(screen, "auto_label_on", 0.0);
  REQUIRE(after_clear.has_value());
  CHECK(same_match(after_clear, ref));
}

TEST_CASE("Phase 6: legacy vs optimized parity on golden fixtures") {
  const auto golden_path = testutil::golden_dir() / "vision_golden.json";
  const Json golden = Json::parse(read_text_file(golden_path));
  const double global_thr = golden["meta"]["global_threshold"].get<double>();

  Vision legacy(fixture_templates(), global_thr, 1);
  Vision opt(fixture_templates(), global_thr, 0);
  std::map<std::string, cv::Mat> screens;
  auto screen_for = [&](const std::string& name) -> const cv::Mat& {
    auto it = screens.find(name);
    if (it != screens.end()) return it->second;
    cv::Mat img = load_screen(name);
    auto [ins, ok] = screens.emplace(name, std::move(img));
    REQUIRE(ok);
    return ins->second;
  };

  for (const auto& c : golden["find_cases"]) {
    const std::string id = c["id"].get<std::string>();
    CAPTURE(id);
    const cv::Mat& img = screen_for(c["image"].get<std::string>());
    std::optional<double> thr;
    if (!c["threshold"].is_null()) thr = c["threshold"].get<double>();
    std::optional<Vision::Region> region;
    if (!c["region"].is_null()) {
      region = Vision::Region{c["region"][0].get<int>(), c["region"][1].get<int>(),
                              c["region"][2].get<int>(), c["region"][3].get<int>()};
    }
    const std::string tpl = c["template"].get<std::string>();
    const auto old_result = legacy.find(img, tpl, thr, region);
    opt.set_frame(img);
    // Query twice per frame so the second query exercises the frame cache.
    const auto new_first = opt.find(img, tpl, thr, region);
    const auto new_second = opt.find(img, tpl, thr, region);
    CHECK(same_match(old_result, new_first));
    CHECK(same_match(old_result, new_second));
  }

  for (const auto& c : golden["find_all_cases"]) {
    const std::string id = c["id"].get<std::string>();
    CAPTURE(id);
    const cv::Mat& img = screen_for(c["image"].get<std::string>());
    std::optional<double> thr;
    if (!c["threshold"].is_null()) thr = c["threshold"].get<double>();
    std::optional<Vision::Region> region;
    if (!c["region"].is_null()) {
      region = Vision::Region{c["region"][0].get<int>(), c["region"][1].get<int>(),
                              c["region"][2].get<int>(), c["region"][3].get<int>()};
    }
    const std::string tpl = c["template"].get<std::string>();
    const int limit = c["limit"].get<int>();
    const double overlap = c["overlap"].get<double>();
    const auto old_matches = legacy.find_all(img, tpl, thr, region, limit, overlap);
    opt.set_frame(img);
    const auto new_matches = opt.find_all(img, tpl, thr, region, limit, overlap);
    REQUIRE(old_matches.size() == new_matches.size());
    for (size_t i = 0; i < old_matches.size(); ++i) {
      CHECK(old_matches[i].name == new_matches[i].name);
      CHECK(old_matches[i].score == new_matches[i].score);
      CHECK(old_matches[i].x == new_matches[i].x);
      CHECK(old_matches[i].y == new_matches[i].y);
      CHECK(old_matches[i].w == new_matches[i].w);
      CHECK(old_matches[i].h == new_matches[i].h);
    }
  }

  // find_any parity across all fixture screens and template orders.
  const std::vector<std::string> orders[] = {
      {"menu_open_btn", "attack_btn", "popup_close", "auto_label_on"},
      {"auto_label_on", "popup_close", "attack_btn", "menu_open_btn"},
      {"popup_close", "auto_label_on", "quest_hud_guide_label", "attack_btn"},
  };
  for (const auto& [image_name, img] : screens) {
    for (const auto& order : orders) {
      CAPTURE(image_name);
      opt.set_frame(img);
      const auto a = opt.find_any(img, order);
      const auto b = legacy.find_any(img, order);
      CHECK(same_match(a, b));
    }
  }
}

TEST_CASE("Phase 6: foreground cache TTL, invalidation and default-off") {
  testbot::ScopedAppRoot root;
  update_state(Json::object({{"current_index", 0}, {"current_id", "acc1"}}));
  Config cfg;
  cfg.sleep_scale = 0.0;
  cfg.stuck_timeout = 0.0;
  cfg.foreground_cache_ms = 1000;
  testbot::FakeDevice device;
  device.cfg = &cfg;
  device.screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  testbot::FakeVision vision;
  testbot::FakeOcr ocr;
  Logger log;
  RagnarokBot bot(device, vision, ocr, cfg, log, 12345);
  bot.sleep_human_override = [] {};
  bot.sleep_plain_override = [](double) {};

  device.foreground_override = cfg.package;
  CHECK(bot.foreground_package() == cfg.package);
  CHECK(bot.game_in_foreground());

  // Within TTL the cached value is returned even if the device changes.
  device.foreground_override = "com.other.app";
  CHECK(bot.foreground_package() == cfg.package);
  bot.invalidate_foreground_cache();
  CHECK(bot.foreground_package() == "com.other.app");

  // Explicit invalidation after start_app (ensure_game_foreground) refreshes.
  device.foreground_override = "com.other.app";
  bot.invalidate_foreground_cache();
  CHECK(bot.foreground_package() == "com.other.app");  // caches "other"
  device.foreground_override = cfg.package;            // actual foreground is the game now
  const int starts_before = device.start_app_calls;
  CHECK_FALSE(bot.ensure_game_foreground());           // cached "other" triggers start_app
  CHECK(device.start_app_calls == starts_before + 1);
  // start_app invalidated the cache, so the next check sees the new foreground.
  CHECK(bot.ensure_game_foreground());

  // handle_return_to_login invalidates cached foreground as part of state change.
  device.foreground_override = "com.other.app";
  bot.invalidate_foreground_cache();
  CHECK(bot.foreground_package() == "com.other.app");
  device.foreground_override = cfg.package;
  (void)bot.handle_return_to_login(device.screen);
  CHECK(bot.foreground_package() == cfg.package);

  // TTL expiry: use a short TTL and wait in real time.
  cfg.foreground_cache_ms = 30;
  bot.cfg.foreground_cache_ms = 30;
  bot.invalidate_foreground_cache();
  device.foreground_override = "com.other.app";
  CHECK(bot.foreground_package() == "com.other.app");
  device.foreground_override = cfg.package;
  CHECK(bot.foreground_package() == "com.other.app");  // still cached
  sleep_seconds(0.06);
  CHECK(bot.foreground_package() == cfg.package);

  // Default (0 ms) = no caching at all.
  Config no_cache_cfg = cfg;
  no_cache_cfg.foreground_cache_ms = 0;
  testbot::FakeDevice dev2;
  dev2.cfg = &no_cache_cfg;
  dev2.screen = cv::Mat::zeros(900, 1600, CV_8UC3);
  Logger log2;
  RagnarokBot bot2(dev2, vision, ocr, no_cache_cfg, log2, 12345);
  dev2.foreground_override = no_cache_cfg.package;
  CHECK(bot2.foreground_package() == no_cache_cfg.package);
  dev2.foreground_override = "com.other.app";
  CHECK(bot2.foreground_package() == "com.other.app");
}
