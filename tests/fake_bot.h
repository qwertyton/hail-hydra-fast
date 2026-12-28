#pragma once

// Test doubles for the automation engine (IBotDevice / IBotVision / IBotOcr),
// mirroring the fake objects used by the Python reference tests.

#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "core/paths.h"
#include "test_utils.h"

#include <opencv2/core/mat.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace testbot {

using hail_hydra::BotRegion;
using hail_hydra::Config;
using hail_hydra::IBotDevice;
using hail_hydra::IBotOcr;
using hail_hydra::IBotVision;
using hail_hydra::Match;
using hail_hydra::OcrLine;

inline std::filesystem::path dist_templates() {
#ifdef HAIL_HYDRA_DIST_DIR
  return std::filesystem::path(HAIL_HYDRA_DIST_DIR) / "templates";
#else
  return std::filesystem::current_path() / "dist" / "templates";
#endif
}

// Points app_root() at a temporary directory for the duration of a test so
// state.json / accounts files never touch the real repo.
struct ScopedAppRoot {
  testutil::TempDir tmp;
  ScopedAppRoot() { hail_hydra::set_app_root_for_tests(tmp.path); }
  ~ScopedAppRoot() { hail_hydra::set_app_root_for_tests({}); }
  ScopedAppRoot(const ScopedAppRoot&) = delete;
  ScopedAppRoot& operator=(const ScopedAppRoot&) = delete;
};

struct FakeDevice : IBotDevice {
  // When cfg is set foreground_package() returns cfg->package like the Python fakes.
  const Config* cfg = nullptr;
  std::string foreground;
  std::optional<std::string> foreground_override;

  std::vector<std::pair<int, int>> taps;
  struct SwipeCall {
    int x1;
    int y1;
    int x2;
    int y2;
    int duration_ms;
  };
  std::vector<SwipeCall> swipes;
  std::vector<std::string> input_texts;
  int clear_text_calls = 0;
  std::vector<std::string> shell_commands;
  int start_app_calls = 0;
  int screenshot_calls = 0;
  int reconnect_calls = 0;
  int launch_calls = 0;
  bool reconnect_result = true;
  std::optional<std::string> serial_value = "127.0.0.1:5555";

  cv::Mat screen;
  std::vector<cv::Mat> screens;
  std::function<void(int, int)> on_tap;
  std::function<cv::Mat()> screenshot_fn;

  std::string foreground_package() override {
    if (foreground_override) return *foreground_override;
    if (cfg != nullptr) return cfg->package;
    return foreground;
  }
  void tap(int x, int y) override {
    taps.emplace_back(x, y);
    if (on_tap) on_tap(x, y);
  }
  void swipe(int x1, int y1, int x2, int y2, int duration_ms) override {
    swipes.push_back({x1, y1, x2, y2, duration_ms});
  }
  void input_text(const std::string& text) override { input_texts.push_back(text); }
  void clear_text() override { ++clear_text_calls; }
  std::string shell(const std::string& command, double) override {
    shell_commands.push_back(command);
    return "";
  }
  void start_app() override { ++start_app_calls; }
  cv::Mat screenshot() override {
    ++screenshot_calls;
    if (screenshot_fn) return screenshot_fn();
    if (!screens.empty()) {
      cv::Mat m = screens.front();
      if (screens.size() > 1) screens.erase(screens.begin());
      return m;
    }
    return screen;
  }
  bool reconnect(double) override {
    ++reconnect_calls;
    return reconnect_result;
  }
  void launch(bool, double) override { ++launch_calls; }
  std::optional<std::string> serial() const override { return serial_value; }
};

struct FakeVision : IBotVision {
  // Key present => exists(name) is true; value nullopt => find() returns nullopt.
  std::unordered_map<std::string, std::optional<Match>> matches;
  std::unordered_map<std::string, std::pair<int, int>> click_offsets;
  bool filter_threshold = false;
  double default_threshold = 0.82;

  std::vector<std::pair<std::string, std::optional<double>>> finds;
  std::vector<std::pair<std::string, std::string>> queries;  // (op, name)
  std::vector<std::pair<std::string, BotRegion>> find_all_calls;

  std::function<std::optional<Match>(const cv::Mat&, const std::string&, std::optional<double>,
                                     std::optional<BotRegion>)>
      find_fn;

  bool exists(const std::string& name) override {
    queries.emplace_back("exists", name);
    return matches.find(name) != matches.end();
  }
  std::optional<Match> find(const cv::Mat& screen, const std::string& name,
                            std::optional<double> threshold,
                            std::optional<BotRegion> region) override {
    queries.emplace_back("find", name);
    finds.emplace_back(name, threshold);
    if (find_fn) return find_fn(screen, name, threshold, region);
    const auto it = matches.find(name);
    if (it == matches.end() || !it->second) return std::nullopt;
    if (filter_threshold) {
      const double thr = threshold ? *threshold : default_threshold;
      if (it->second->score < thr) return std::nullopt;
    }
    return it->second;
  }
  std::vector<Match> find_all(const cv::Mat& screen, const std::string& name,
                              std::optional<double> threshold, std::optional<BotRegion> region,
                              int limit, double overlap) override {
    queries.emplace_back("find_all", name);
    (void)screen;
    (void)limit;
    (void)overlap;
    if (region) find_all_calls.emplace_back(name, *region);
    std::vector<Match> out;
    const auto it = matches.find(name);
    if (it == matches.end() || !it->second) return out;
    const Match& m = *it->second;
    if (filter_threshold) {
      const double thr = threshold ? *threshold : default_threshold;
      if (m.score < thr) return out;
    }
    if (region) {
      const auto& r = *region;
      if (m.x < r[0] || m.y < r[1] || m.x + m.w > r[2] || m.y + m.h > r[3]) return out;
    }
    out.push_back(m);
    return out;
  }
  std::optional<std::pair<int, int>> click_offset(const std::string& name) override {
    const auto it = click_offsets.find(name);
    if (it == click_offsets.end()) return std::nullopt;
    return it->second;
  }
  std::optional<std::filesystem::path> resolve(const std::string& name) override {
    (void)name;
    return std::nullopt;
  }
  std::pair<std::optional<Match>, cv::Mat> wait_for(const std::function<cv::Mat()>& grab,
                                                    const std::string& name, double timeout,
                                                    double interval,
                                                    std::optional<double> threshold,
                                                    std::optional<BotRegion> region) override {
    (void)timeout;
    (void)interval;
    cv::Mat screen = grab();
    auto m = find(screen, name, threshold, region);
    return {m, screen};
  }
};

struct FakeOcr : IBotOcr {
  std::vector<OcrLine> lines;
  std::string error;
  std::vector<std::pair<int, int>> image_sizes;
  std::function<std::vector<OcrLine>(const cv::Mat&)> on_recognize;

  std::vector<OcrLine> recognize(const cv::Mat& image, double) override {
    image_sizes.emplace_back(image.cols, image.rows);
    if (on_recognize) return on_recognize(image);
    return lines;
  }
  std::string last_error() const override { return error; }
};

}  // namespace testbot
