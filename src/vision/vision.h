#pragma once

#include "core/json_util.h"
#include "vision/match.h"

#include <opencv2/core/mat.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace hail_hydra {

// Per-template metadata (bot/vision.py Vision._load info dict).
struct TemplateInfo {
  std::filesystem::path path;
  cv::Mat img;
  cv::Mat mask;  // empty when unused
  int w = 0;
  int h = 0;
  bool has_alpha = false;
  std::string mode = "rgb";
  std::optional<double> threshold;
  std::optional<std::array<int, 4>> region;
  std::optional<std::pair<int, int>> click_offset;
  int mask_min = 180;
  int mask_spread = 40;
  bool gray = false;
};

// Phase 1 faithful port of bot/vision.py (no batch pool / frame cache yet).
class Vision {
 public:
  using Region = std::array<int, 4>;
  using GrabFn = std::function<cv::Mat()>;

  explicit Vision(std::filesystem::path templates_dir, double threshold = 0.82);

  const std::filesystem::path& templates_dir() const { return templates_dir_; }
  double threshold() const { return threshold_; }

  // Order: Path(name), <dir>/<name>, then .png/.jpg/.jpeg/.bmp.
  std::optional<std::filesystem::path> resolve(const std::string& name) const;
  bool exists(const std::string& name) const;
  std::vector<std::string> template_names() const;

  const TemplateInfo& load(const std::string& name);
  void clear_cache();

  double threshold_for(const std::string& name, std::optional<double> threshold = std::nullopt);
  std::optional<std::pair<int, int>> click_offset(const std::string& name);

  // white_text mask: min(B,G,R) > mask_min && (max-min) < mask_spread -> 255 else 0.
  static cv::Mat white_mask(const cv::Mat& img, int mask_min = 180, int mask_spread = 40);

  std::optional<Match> find(const cv::Mat& screen, const std::string& name,
                            std::optional<double> threshold = std::nullopt,
                            std::optional<Region> region = std::nullopt);

  std::vector<Match> find_all(const cv::Mat& screen, const std::string& name,
                              std::optional<double> threshold = std::nullopt,
                              std::optional<Region> region = std::nullopt, int limit = 20,
                              double overlap = 0.3);

  std::pair<std::optional<Match>, cv::Mat> wait_for(const GrabFn& grab, const std::string& name,
                                                    double timeout = 10.0, double interval = 0.5,
                                                    std::optional<double> threshold = std::nullopt,
                                                    std::optional<Region> region = std::nullopt);

  // Green boxes + "name score" labels (used by CLI find).
  static cv::Mat annotate(const cv::Mat& screen, const std::vector<Match>& matches);

 private:
  struct MatchMap {
    cv::Mat res;
    int ox = 0;
    int oy = 0;
    int tw = 0;
    int th = 0;
  };

  double effective_threshold(const TemplateInfo& tpl, std::optional<double> threshold) const;
  MatchMap match_map(const cv::Mat& screen, const TemplateInfo& tpl,
                     const std::optional<Region>& region) const;

  std::filesystem::path templates_dir_;
  double threshold_;
  std::unordered_map<std::string, TemplateInfo> cache_;
};

}  // namespace hail_hydra
