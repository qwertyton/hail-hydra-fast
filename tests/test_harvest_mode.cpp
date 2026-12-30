#include <doctest/doctest.h>

#include "core/config.h"
#include "harvest/logic.h"
#include "harvest/settings.h"

#include <opencv2/core.hpp>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

class FakeDevice : public HarvestDevice {
 public:
  void tap(int x, int y) override { taps.emplace_back(x, y); }
  cv::Mat screenshot() override { return {}; }
  std::string foreground_package() override { return ""; }
  void start_app() override { ++start_app_calls; }

  std::vector<std::pair<int, int>> taps;
  int start_app_calls = 0;
};

class FakeBaseVision : public HarvestVision {
 public:
  bool exists(const std::string&) override { return false; }
  std::optional<Match> find(const cv::Mat&, const std::string&) override { return std::nullopt; }
  std::optional<std::pair<int, int>> click_offset(const std::string&) override {
    return std::nullopt;
  }
  fs::path templates_dir() const override { return fs::path("."); }
};

struct ScreenScript {
  std::vector<std::set<std::string>> screens;
  int pos = 0;
  int grabs = 0;

  cv::Mat grab() {
    ++grabs;
    const int idx = std::min(pos, static_cast<int>(screens.size()) - 1);
    ++pos;
    cv::Mat m(9, 16, CV_8UC1, cv::Scalar(static_cast<unsigned char>(std::max(0, idx))));
    return m;
  }
};

class FakeHarvestVision : public HarvestVision {
 public:
  FakeHarvestVision(std::set<std::string> names, ScreenScript* script)
      : names_(std::move(names)), script_(script) {}

  bool exists(const std::string& name) override { return names_.count(name) != 0; }

  std::optional<Match> find(const cv::Mat& screen, const std::string& name) override {
    if (screen.empty() || screen.type() != CV_8UC1) return std::nullopt;
    const int idx = static_cast<int>(screen.at<unsigned char>(0, 0));
    if (idx < 0 || idx >= static_cast<int>(script_->screens.size())) return std::nullopt;
    if (names_.count(name) != 0 && script_->screens[static_cast<size_t>(idx)].count(name) != 0) {
      Match m;
      m.name = name;
      m.score = 0.95;
      m.x = 10;
      m.y = 10;
      m.w = 10;
      m.h = 10;
      return m;
    }
    return std::nullopt;
  }

  std::optional<std::pair<int, int>> click_offset(const std::string& name) override {
    if (name == "nav/gather_prompt") return std::make_pair(60, 22);
    if (name == "nav/confirm_gather") return std::make_pair(146, 38);
    return std::nullopt;
  }

  std::vector<Match> find_all(const cv::Mat& screen, const std::string& name, int x1, int y1,
                              int x2, int y2, int limit) override {
    if (!prompt_candidates.empty() && name == "nav/gather_prompt") return prompt_candidates;
    return HarvestVision::find_all(screen, name, x1, y1, x2, y2, limit);
  }

  double glyph_error(const cv::Mat& screen, const std::string& name, int x1, int y1, int x2,
                     int y2) override {
    (void)screen;
    (void)y1;
    (void)x2;
    (void)y2;
    if (!accepted_glyph.empty()) {
      if (name == accepted_glyph && x1 >= accepted_x_min && x1 <= accepted_x_max) {
        return accepted_error;
      }
      return rejected_error;
    }
    return 0.0;
  }

  fs::path templates_dir() const override { return fs::path("fake-harvest-templates"); }

  std::vector<Match> prompt_candidates;
  std::string accepted_glyph;
  int accepted_x_min = 0;
  int accepted_x_max = 0;
  double accepted_error = 34.0;
  double rejected_error = 64.0;

 private:
  std::set<std::string> names_;
  ScreenScript* script_;
};

class FakeHarvestOcr : public HarvestOcr {
 public:
  std::vector<std::vector<OcrLine>> responses;
  int index = 0;

  std::vector<OcrLine> recognize(const cv::Mat&) override {
    if (responses.empty()) return {};
    if (index >= static_cast<int>(responses.size())) return responses.back();
    return responses[static_cast<size_t>(index++)];
  }
};

class TestHarvestBot : public HarvestBot {
 public:
  TestHarvestBot(HarvestDevice& device, HarvestVision& vision, Config cfg,
                 HarvestVision& harvest_vision, HarvestConfig hcfg, StatusCallback status_cb,
                 ScreenScript* script, HarvestOcr* ocr = nullptr)
      : HarvestBot(device, vision, std::move(cfg), harvest_vision, std::move(hcfg),
                   std::move(status_cb), ocr),
        script_(script) {}

  cv::Mat grab() override { return script_->grab(); }
  bool ensure_game_foreground() override { return true; }
  bool _can_act_on_game() override { return true; }
  bool _is_landscape(const cv::Mat&) override { return true; }
  void sleep_human(std::optional<double> lo, std::optional<double> hi) override {
    (void)lo;
    (void)hi;
  }

 private:
  ScreenScript* script_;
};

HarvestConfig default_cfg() {
  HarvestConfig cfg;
  cfg.instance = 1;
  cfg.selected_item = "collect/herb_01";
  cfg.continuous = false;
  cfg.max_cycles = 1;
  cfg.detect_interval = 0.001;
  cfg.start_cooldown = 0.0;
  cfg.item_tap_delay = 0.0;
  cfg.nav_delay = 0.0;
  cfg.confirm_delay = 0.0;
  return cfg;
}

std::set<std::string> default_vision_names() {
  return {
      "items/collect/herb_01", "nav/menu_open",    "nav/life_jobs",
      "nav/tab_collect",      "nav/start_collect", "nav/stop_full",
      "nav/gather_prompt",    "nav/confirm_gather",
  };
}

class BotHarness {
 public:
  BotHarness(std::vector<std::set<std::string>> screens, HarvestConfig hcfg,
             std::set<std::string> vision_names, HarvestOcr* ocr = nullptr)
      : script_{std::move(screens)},
        harvest_vision_(std::move(vision_names), &script_),
        bot_(device_, base_vision_, Config{}, harvest_vision_, std::move(hcfg),
             [this](const Json& payload) { statuses.push_back(payload); }, &script_, ocr) {}

  FakeDevice device_;
  FakeBaseVision base_vision_;
  ScreenScript script_;
  FakeHarvestVision harvest_vision_;
  std::vector<Json> statuses;
  TestHarvestBot bot_;
};

bool any_status_cycles(const std::vector<Json>& statuses, int cycles) {
  for (const auto& s : statuses) {
    if (s.contains("cycles") && s["cycles"].is_number_integer() &&
        s["cycles"].get<int>() == cycles) {
      return true;
    }
  }
  return false;
}

bool any_status_state(const std::vector<Json>& statuses, const std::string& state) {
  for (const auto& s : statuses) {
    if (s.contains("state") && s["state"] == state) return true;
  }
  return false;
}

bool any_status_message_contains(const std::vector<Json>& statuses, const std::string& needle) {
  for (const auto& s : statuses) {
    if (s.contains("message") && s["message"].is_string() &&
        s["message"].get<std::string>().find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

}  // namespace

TEST_CASE("Harvest loop: full navigation select item and press start") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  BotHarness h({{"nav/menu_open"},
                {"nav/life_jobs"},
                {"nav/tab_collect"},
                {"items/collect/herb_01"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {"items/collect/herb_01", "nav/start_collect"}},
               cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(1);
  CHECK(cycles == 1);
  CHECK(h.device_.taps.size() == 5);
  CHECK(h.script_.grabs == 7);
  CHECK(any_status_cycles(h.statuses, 1));
  CHECK(any_status_state(h.statuses, "selecting"));
}

TEST_CASE("Harvest loop: retries start tap when start screen does not change") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  cfg.start_cooldown = 0.2;  // retry grace uses max(0.5s, start_cooldown)
  std::vector<std::set<std::string>> screens(
      7, {"items/collect/herb_01", "nav/start_collect"});
  screens.push_back({"items/collect/herb_01"});
  screens.push_back({"items/collect/herb_01"});
  screens.push_back({"items/collect/herb_01", "nav/start_collect"});
  BotHarness h(std::move(screens), cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(1);
  CHECK(cycles == 1);
  // item tap, first (ignored) start tap, retried start tap (no re-tap item).
  CHECK(h.device_.taps.size() == 3);
  CHECK(h.script_.grabs >= 9);
}

TEST_CASE("Harvest loop: does not press start before configured item is selected") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  BotHarness h({{"nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01"},
                {"items/collect/herb_01", "nav/start_collect"}},
               cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(1);
  CHECK(cycles == 1);
  int selecting_idx = -1;
  int harvesting_idx = -1;
  for (int i = 0; i < static_cast<int>(h.statuses.size()); ++i) {
    if (!h.statuses[static_cast<size_t>(i)].contains("state")) continue;
    const auto& st = h.statuses[static_cast<size_t>(i)]["state"];
    if (st == "selecting" && selecting_idx < 0) selecting_idx = i;
    if (st == "harvesting" && harvesting_idx < 0) harvesting_idx = i;
  }
  REQUIRE(selecting_idx >= 0);
  REQUIRE(harvesting_idx >= 0);
  CHECK(selecting_idx < harvesting_idx);
}

TEST_CASE("Harvest loop: ignores field gather prompt before selecting item from Life Jobs") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  BotHarness h({{"nav/gather_prompt", "nav/menu_open"},
                {"nav/life_jobs"},
                {"nav/tab_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {"nav/gather_prompt"},
                {"nav/gather_prompt"},
                {"nav/gather_prompt"},
                {"nav/confirm_gather"},
                {"items/collect/herb_01"},
                {"items/collect/herb_01", "nav/start_collect"}},
               cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(1);
  CHECK(cycles == 1);
  REQUIRE(h.device_.taps.size() == 7);
  CHECK(h.device_.taps[0] == std::make_pair(15, 15));   // menu_open, not field prompt
  CHECK(h.device_.taps[1] == std::make_pair(15, 15));   // life_jobs
  CHECK(h.device_.taps[2] == std::make_pair(15, 15));   // tab_collect
  CHECK(h.device_.taps[3] == std::make_pair(15, 15));   // item
  CHECK(h.device_.taps[4] == std::make_pair(15, 15));   // start
  CHECK(h.device_.taps[5] == std::make_pair(70, 32));   // gather prompt (after start)
  CHECK(h.device_.taps[6] == std::make_pair(156, 48));  // confirm gather
}

TEST_CASE("Harvest loop: picks the gather label whose icon matches the selected item") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  auto names = default_vision_names();
  names.insert("label_icons/collect/herb_01");
  BotHarness h({{"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {},
                {},
                {}},
               cfg, names);
  // Highest golden-frame score is the wrong item label; the target item label
  // is second but matches the configured item's icon glyph.
  Match wrong;
  wrong.name = "nav/gather_prompt";
  wrong.score = 0.98;
  wrong.x = 300;
  wrong.y = 400;
  wrong.w = 14;
  wrong.h = 44;
  Match target;
  target.name = "nav/gather_prompt";
  target.score = 0.94;
  target.x = 600;
  target.y = 300;
  target.w = 14;
  target.h = 44;
  h.harvest_vision_.prompt_candidates = {wrong, target};
  h.harvest_vision_.accepted_glyph = "label_icons/collect/herb_01";
  h.harvest_vision_.accepted_x_min = 610;
  h.harvest_vision_.accepted_x_max = 640;

  const int cycles = h.bot_.task_harvest(1, [&] { return h.device_.taps.size() >= 3; });
  CHECK(cycles == 1);
  REQUIRE(h.device_.taps.size() == 3);
  CHECK(h.device_.taps[0] == std::make_pair(15, 15));  // item
  CHECK(h.device_.taps[1] == std::make_pair(15, 15));  // start
  CHECK(h.device_.taps[2] == std::make_pair(660, 322));  // target label, not wrong label
}

TEST_CASE("Harvest loop: ignores gather labels that do not match the selected item") {
  HarvestConfig cfg = default_cfg();
  auto names = default_vision_names();
  names.insert("label_icons/collect/herb_01");
  BotHarness h({{"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {},
                {},
                {}},
               cfg, names);
  Match wrong;
  wrong.name = "nav/gather_prompt";
  wrong.score = 0.98;
  wrong.x = 300;
  wrong.y = 400;
  wrong.w = 14;
  wrong.h = 44;
  h.harvest_vision_.prompt_candidates = {wrong};
  h.harvest_vision_.accepted_glyph = "label_icons/collect/herb_01";
  h.harvest_vision_.accepted_x_min = 610;
  h.harvest_vision_.accepted_x_max = 640;
  const int cycles = h.bot_.task_harvest(1, [&] { return h.script_.grabs >= 10; });
  CHECK(cycles == 1);
  // Only item + start taps; the wrong-item gather label is never pressed.
  CHECK(h.device_.taps.size() == 2);
}

TEST_CASE("Harvest loop: waits without tapping until Vitality is below per-gather cost") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  std::vector<std::set<std::string>> screens = {
      {"items/collect/herb_01", "nav/start_collect"},
      {"items/collect/herb_01", "nav/start_collect"},
      {"nav/gather_prompt"},
      {"nav/gather_prompt"},
      {"nav/gather_prompt"},
      {"nav/confirm_gather"},
  };
  for (int i = 0; i < 12; ++i) {
    screens.push_back({"nav/gather_prompt", "nav/confirm_gather"});
  }
  FakeHarvestOcr ocr;
  ocr.responses = {
      std::vector<OcrLine>{OcrLine{"Vitality ที่เหลือ: 400", 0, 0, 100, 20}},
      std::vector<OcrLine>{OcrLine{"ใช้ Vitality: 20/400", 0, 0, 100, 20}},
      std::vector<OcrLine>{OcrLine{"Vitality ที่เหลือ: 400", 0, 0, 100, 20}},
      std::vector<OcrLine>{OcrLine{"Vitality ที่เหลือ: 25", 0, 0, 100, 20}},
      std::vector<OcrLine>{OcrLine{"Vitality ที่เหลือ: 15", 0, 0, 100, 20}},
  };
  BotHarness h(std::move(screens), cfg, default_vision_names(), &ocr);
  const int cycles =
      h.bot_.task_harvest(1, [&] { return h.script_.grabs >= 300; });
  CHECK(cycles == 1);
  // item, start, gather prompt, confirm — nothing pressed during auto-gather.
  CHECK(h.device_.taps.size() == 4);
  CHECK(any_status_message_contains(h.statuses, "Vitality ไม่พอสำหรับเก็บเกี่ยวต่อ"));
  CHECK(h.bot_.vitality_exhausted());
}

TEST_CASE("Harvest loop: detects already exhausted Vitality right after start") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  FakeHarvestOcr ocr;
  ocr.responses = {
      std::vector<OcrLine>{OcrLine{"Vitality ที่เหลือ: 0", 0, 0, 100, 20}},
  };
  BotHarness h({{"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {}},
               cfg, default_vision_names(), &ocr);
  const int cycles = h.bot_.task_harvest(1, [&] { return h.script_.grabs >= 50; });
  CHECK(cycles == 1);
  CHECK(h.device_.taps.size() == 2);
  CHECK(h.bot_.vitality_exhausted());
  CHECK(any_status_message_contains(h.statuses, "Vitality ไม่พอสำหรับเก็บเกี่ยวต่อ"));
}

TEST_CASE("Harvest loop: gather prompt and confirm popup are tapped") {
  HarvestConfig cfg = default_cfg();
  BotHarness h({{"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {"nav/gather_prompt"},
                {"nav/gather_prompt"},
                {"nav/gather_prompt"},
                {"nav/confirm_gather"},
                {"nav/gather_prompt"},
                {"items/collect/herb_01", "nav/start_collect"}},
               cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(1);
  CHECK(cycles == 1);
  const std::vector<std::pair<int, int>> expected = {
      {15, 15},   // item
      {15, 15},   // start
      {70, 32},   // gather prompt (top-left 10,10 + offset 60,22)
      {156, 48},  // confirm (top-left 10,10 + offset 146,38)
      {70, 32},   // next gather prompt
  };
  REQUIRE(h.device_.taps.size() == expected.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    CHECK(h.device_.taps[i].first == expected[i].first);
    CHECK(h.device_.taps[i].second == expected[i].second);
  }
  CHECK(any_status_message_contains(h.statuses, "ยืนยันการเก็บเกี่ยว"));
}

TEST_CASE("Harvest loop: stops when stop template visible") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 5;
  cfg.stop_templates = {"nav/stop_full"};
  BotHarness h({{"nav/stop_full"}}, cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(5);
  CHECK(cycles == 0);
  CHECK(h.device_.taps.empty());
  CHECK(h.script_.grabs == 1);
  CHECK(any_status_message_contains(h.statuses, "nav/stop_full"));
}

TEST_CASE("Harvest loop: missing start template raises") {
  HarvestConfig cfg = default_cfg();
  BotHarness h({}, cfg, {"items/collect/herb_01"});
  CHECK_THROWS_AS(h.bot_.task_harvest(1), HarvestFileNotFound);
  CHECK(h.device_.taps.empty());
}

TEST_CASE("Harvest loop: missing item template raises") {
  HarvestConfig cfg = default_cfg();
  BotHarness h({}, cfg, {});
  CHECK_THROWS_AS(h.bot_.task_harvest(1), HarvestFileNotFound);
}

TEST_CASE("Harvest loop: unselected item raises") {
  HarvestConfig cfg = default_cfg();
  cfg.selected_item = std::nullopt;
  BotHarness h({}, cfg, default_vision_names());
  CHECK_THROWS_AS(h.bot_.task_harvest(1), HarvestValueError);
}

TEST_CASE("Harvest loop: optional nav templates can be missing") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 1;
  BotHarness h({{"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {"items/collect/herb_01", "nav/start_collect"}},
               cfg, {"items/collect/herb_01", "nav/start_collect"});
  const int cycles = h.bot_.task_harvest(1);
  CHECK(cycles == 1);
  CHECK(h.device_.taps.size() == 2);
  CHECK(h.script_.grabs == 4);
}

TEST_CASE("Harvest loop: stop_check ends continuous loop") {
  HarvestConfig cfg = default_cfg();
  cfg.continuous = true;
  cfg.max_cycles = 1;
  BotHarness h({{"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {"items/collect/herb_01", "nav/start_collect"},
                {"items/collect/herb_01", "nav/start_collect"},
                {},
                {"items/collect/herb_01", "nav/start_collect"}},
               cfg, default_vision_names());
  int last_cycles = 0;
  h.bot_.set_status_callback([&last_cycles](const Json& payload) {
    if (payload.contains("cycles") && payload["cycles"].is_number_integer()) {
      const int n = payload["cycles"].get<int>();
      if (n != 0) last_cycles = n;
    }
  });
  const int cycles = h.bot_.task_harvest(
      std::nullopt, [&last_cycles] { return last_cycles >= 2; });
  CHECK(cycles == 2);
  CHECK(last_cycles == 2);
  CHECK(h.device_.taps.size() >= 4);
}

TEST_CASE("Harvest loop: idle screen waits without tapping") {
  HarvestConfig cfg = default_cfg();
  cfg.max_cycles = 3;
  BotHarness h({{}}, cfg, default_vision_names());
  const int cycles = h.bot_.task_harvest(3, [&h] { return h.script_.grabs >= 3; });
  CHECK(cycles == 0);
  CHECK(h.device_.taps.empty());
  CHECK(h.script_.grabs >= 3);
}

TEST_CASE("Harvest loop: default nav template names match design") {
  const Json nav = default_nav_templates();
  CHECK(nav["menu_open"] == "nav/menu_open");
  CHECK(nav["life_jobs"] == "nav/life_jobs");
  CHECK(nav["start"]["mining"] == "nav/start_mining");
  CHECK(nav["tab"]["collect"] == "nav/tab_collect");
  CHECK(nav["gather_prompt"] == "nav/gather_prompt");
  CHECK(nav["confirm"] == "nav/confirm_gather");
}
