#pragma once

#include "core/json_util.h"
#include "vision/match.h"

#include <opencv2/core/mat.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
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

// Port of bot/vision.py with the Phase 6 optimizations from SPEC.md 3.3.1:
//   match_threads == 1 -> legacy serial path, no frame cache, no preload.
//   match_threads == 0 -> auto: min(8, hardware_concurrency) workers; >1 -> N workers.
//   match_threads != 1 -> per-frame result cache + background template preload
//                         + parallel find_any (results always in input order).
class Vision {
 public:
  using Region = std::array<int, 4>;
  using GrabFn = std::function<cv::Mat()>;

  explicit Vision(std::filesystem::path templates_dir, double threshold = 0.82,
                  int match_threads = 0);
  ~Vision();
  Vision(const Vision&) = delete;
  Vision& operator=(const Vision&) = delete;

  const std::filesystem::path& templates_dir() const { return templates_dir_; }
  double threshold() const { return threshold_; }

  int match_threads() const { return match_threads_.load(); }
  void set_match_threads(int threads);
  bool optimization_enabled() const { return match_threads_.load() != 1; }
  int effective_workers() const;

  // Order: Path(name), <dir>/<name>, then .png/.jpg/.jpeg/.bmp.
  std::optional<std::filesystem::path> resolve(const std::string& name) const;
  bool exists(const std::string& name) const;
  std::vector<std::string> template_names() const;

  const TemplateInfo& load(const std::string& name);
  // Clears the template load cache, the frame cache and the exists cache.
  void clear_cache();

  double threshold_for(const std::string& name, std::optional<double> threshold = std::nullopt);
  std::optional<std::pair<int, int>> click_offset(const std::string& name);

  // white_text mask: min(B,G,R) > mask_min && (max-min) < mask_spread -> 255 else 0.
  static cv::Mat white_mask(const cv::Mat& img, int mask_min = 180, int mask_spread = 40);

  // ---- Phase 6 frame cache (no-ops when match_threads == 1) ----
  // Marks the start of a new frame: clears cached find/exists results and keeps
  // a reference to `screen` so the allocator cannot reuse its address while the
  // cache is valid. Calling find()/find_any() with a different Mat also starts a
  // new frame automatically (pointer + dims + type + step identity).
  void set_frame(const cv::Mat& screen);
  void clear_frame_cache();
  std::size_t frame_generation() const;

  // ---- Phase 6 preload ----
  // Loads templates into the cache (missing/broken templates are skipped).
  void preload(const std::vector<std::string>& names);
  // Starts a background thread that preloads templates (does not block).
  void preload_async(const std::vector<std::string>& names);
  // Waits for the background preload thread (if any) to finish.
  void wait_preload();

  std::optional<Match> find(const cv::Mat& screen, const std::string& name,
                            std::optional<double> threshold = std::nullopt,
                            std::optional<Region> region = std::nullopt);

  // Same as find() but resizes the template by `scale` first. Harvest uses
  // this to match the smaller item-grid icons from templates captured on the
  // larger item-detail preview.
  std::optional<Match> find_scaled(const cv::Mat& screen, const std::string& name, double scale,
                                   std::optional<double> threshold = std::nullopt,
                                   std::optional<Region> region = std::nullopt);

  // Mean absolute BGR error (0..255) of a masked glyph template best aligned
  // inside `region` (used to verify which floating item label matches the
  // selected harvest item). Returns a large value when it cannot be evaluated.
  double glyph_error(const cv::Mat& screen, const std::string& name,
                     std::optional<Region> region = std::nullopt);

  // Priority search: iterate `names` in order, first hit wins (Python find_any).
  // With optimization enabled the individual template matches are computed in
  // parallel, but the returned match is still the first name in input order.
  std::optional<Match> find_any(const cv::Mat& screen, const std::vector<std::string>& names,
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

  class BatchPool;

  double effective_threshold(const TemplateInfo& tpl, std::optional<double> threshold) const;
  MatchMap match_map(const cv::Mat& screen, const TemplateInfo& tpl,
                     const std::optional<Region>& region) const;
  std::optional<Match> find_impl(const cv::Mat& screen, const std::string& name,
                                 std::optional<double> threshold,
                                 std::optional<Region> region, bool use_cache);

  // Frame cache helpers.
  struct FrameCacheState;
  void touch_frame(const cv::Mat& screen);
  static std::string make_cache_key(const std::string& name, double thr,
                                    const std::optional<Region>& region);

  std::filesystem::path templates_dir_;
  double threshold_;

  // Template load cache (thread-safe; load() is called from preload thread and
  // from find_any workers).
  mutable std::mutex load_mutex_;
  std::unordered_map<std::string, std::unique_ptr<TemplateInfo>> cache_;

  // Frame cache (guarded by frame_mutex_).
  mutable std::mutex frame_mutex_;
  std::unique_ptr<FrameCacheState> frame_state_;

  std::atomic<int> match_threads_{0};
  std::mutex executor_mutex_;
  std::unique_ptr<BatchPool> pool_;
  int pool_workers_ = 0;

  std::mutex preload_mutex_;
  std::thread preload_thread_;
  std::atomic<bool> preload_stop_{false};
};

}  // namespace hail_hydra
