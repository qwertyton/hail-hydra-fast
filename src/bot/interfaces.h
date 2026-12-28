#pragma once

// Abstract device / vision / OCR interfaces for the automation engine so the
// bot can be unit-tested without MuMu, real templates or PowerShell (SPEC.md 8).

#include "ocr/ocr.h"
#include "vision/match.h"

#include <opencv2/core/mat.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

using BotRegion = std::array<int, 4>;

// Subset of bot/device.py MumuDevice used by RagnarokBot.
class IBotDevice {
 public:
  virtual ~IBotDevice() = default;
  virtual std::string foreground_package() = 0;
  virtual void tap(int x, int y) = 0;
  virtual void swipe(int x1, int y1, int x2, int y2, int duration_ms = 300) = 0;
  virtual void input_text(const std::string& text) = 0;
  virtual void clear_text() = 0;
  virtual std::string shell(const std::string& command, double timeout_sec = 20.0) = 0;
  virtual void start_app() = 0;
  virtual cv::Mat screenshot() = 0;
  virtual bool reconnect(double wait_sec = 5.0) = 0;
  virtual void launch(bool wait = true, double timeout_sec = 180.0) = 0;
  virtual std::optional<std::string> serial() const = 0;
};

// Subset of bot/vision.py Vision used by RagnarokBot.
class IBotVision {
 public:
  virtual ~IBotVision() = default;
  virtual bool exists(const std::string& name) = 0;
  virtual std::optional<Match> find(const cv::Mat& screen, const std::string& name,
                                    std::optional<double> threshold = std::nullopt,
                                    std::optional<BotRegion> region = std::nullopt) = 0;
  // Default keeps the Python loop (exists then find in name order); real Vision
  // overrides this with the Phase 6 batch priority search.
  virtual std::optional<Match> find_any(const cv::Mat& screen,
                                        const std::vector<std::string>& names,
                                        std::optional<BotRegion> region = std::nullopt) {
    for (const auto& name : names) {
      if (!exists(name)) continue;
      auto m = find(screen, name, std::nullopt, region);
      if (m) return m;
    }
    return std::nullopt;
  }
  // Phase 6 frame boundary hook (no-op for fakes/legacy).
  virtual void begin_frame(const cv::Mat&) {}
  virtual std::vector<Match> find_all(const cv::Mat& screen, const std::string& name,
                                      std::optional<double> threshold = std::nullopt,
                                      std::optional<BotRegion> region = std::nullopt,
                                      int limit = 20, double overlap = 0.3) = 0;
  virtual std::optional<std::pair<int, int>> click_offset(const std::string& name) = 0;
  virtual std::optional<std::filesystem::path> resolve(const std::string& name) = 0;
  virtual std::pair<std::optional<Match>, cv::Mat> wait_for(
      const std::function<cv::Mat()>& grab, const std::string& name, double timeout = 10.0,
      double interval = 0.5, std::optional<double> threshold = std::nullopt,
      std::optional<BotRegion> region = std::nullopt) = 0;
};

// Subset of bot/ocr.py module functions used by RagnarokBot.
class IBotOcr {
 public:
  virtual ~IBotOcr() = default;
  virtual std::vector<OcrLine> recognize(const cv::Mat& image, double timeout_sec = 10.0) = 0;
  virtual std::string last_error() const = 0;
};

}  // namespace hail_hydra
