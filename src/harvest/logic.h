#pragma once

#include "core/config.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "harvest/settings.h"
#include "ocr/ocr.h"
#include "vision/match.h"

#include <opencv2/core/mat.hpp>

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

// Python FileNotFoundError raised by HarvestBot.task_harvest() when a required
// harvest template is missing (worker maps this to exit code 2).
class HarvestFileNotFound : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Python ValueError("ยังไม่ได้เลือกไอเทมสำหรับโหมด Harvest").
class HarvestValueError : public std::invalid_argument {
 public:
  using std::invalid_argument::invalid_argument;
};

// Thin device/vision seams so HarvestBot can be unit-tested with fakes (like
// the Python tests monkeypatching RagnarokBot + fake Vision).
class HarvestDevice {
 public:
  virtual ~HarvestDevice() = default;
  virtual void tap(int x, int y) = 0;
  virtual cv::Mat screenshot() = 0;
  virtual std::string foreground_package() = 0;
  virtual void start_app() = 0;
};

class HarvestVision {
 public:
  virtual ~HarvestVision() = default;
  virtual bool exists(const std::string& name) = 0;
  virtual std::optional<Match> find(const cv::Mat& screen, const std::string& name) = 0;
  // Optional scaled match for templates whose art is larger than the in-game
  // grid slot (default falls back to find() for simple test fakes).
  virtual std::optional<Match> find_scaled(const cv::Mat& screen, const std::string& name,
                                           double scale, double threshold, int x1, int y1, int x2,
                                           int y2) {
    (void)scale;
    (void)threshold;
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    return find(screen, name);
  }
  virtual std::optional<std::pair<int, int>> click_offset(const std::string& name) = 0;
  // Optional all-matches search for the golden gather-label frame.
  virtual std::vector<Match> find_all(const cv::Mat& screen, const std::string& name, int x1,
                                      int y1, int x2, int y2, int limit) {
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    (void)limit;
    auto m = find(screen, name);
    if (m) return {*m};
    return {};
  }
  // Color error (0..255) of the selected item's label-icon glyph inside a
  // candidate label region. Default 0 lets simple fakes accept any label.
  virtual double glyph_error(const cv::Mat& screen, const std::string& name, int x1, int y1,
                             int x2, int y2) {
    (void)screen;
    (void)name;
    (void)x1;
    (void)y1;
    (void)x2;
    (void)y2;
    return 0.0;
  }
  virtual std::filesystem::path templates_dir() const = 0;
};

// Optional OCR seam used by HarvestBot to read Vitality numbers.
class HarvestOcr {
 public:
  virtual ~HarvestOcr() = default;
  virtual std::vector<OcrLine> recognize(const cv::Mat& image) = 0;
};

// Module-level logger (name "bot" / "bot.harvest" / "bot.automation").
Logger& harvest_logger();

using StatusCallback = std::function<void(const Json&)>;

// Port of modes/harvest/logic.py HarvestBot (isolated from quest/farm logic).
class HarvestBot {
 public:
  HarvestBot(HarvestDevice& device, HarvestVision& vision, Config cfg,
             HarvestVision& harvest_vision, HarvestConfig harvest_cfg,
             StatusCallback status_cb = {}, HarvestOcr* ocr = nullptr);
  virtual ~HarvestBot() = default;

  void set_status_callback(StatusCallback cb) { status_cb_ = std::move(cb); }

  int task_harvest(std::optional<int> max_cycles = std::nullopt,
                   std::function<bool()> stop_check = {});

  void request_stop();
  bool running() const { return running_; }
  int cycles() const { return cycles_; }
  bool vitality_exhausted() const { return vitality_exhausted_; }

  // Base helpers from bot/automation.py used by the harvest loop (read-only reuse).
  bool handle_interrupt_prompt(const cv::Mat& screen);
  bool handle_death_screen(const cv::Mat& screen);
  std::optional<Match> handle_popups(const cv::Mat& screen,
                                     const std::vector<std::string>& extra = {},
                                     bool quick = false);

  // Virtual seams (Python tests monkeypatch these on the instance).
  virtual cv::Mat grab();
  virtual bool ensure_game_foreground();
  virtual bool _can_act_on_game();
  virtual bool _is_landscape(const cv::Mat& screen);
  virtual void sleep_human(std::optional<double> lo = std::nullopt,
                           std::optional<double> hi = std::nullopt);

 private:
  void _emit(const std::string& state, const std::string& message,
             const Json& extra = Json::object());
  bool _h_exists(const std::optional<std::string>& name);
  std::optional<Match> _h_find(const cv::Mat& screen, const std::optional<std::string>& name);
  std::optional<Match> _h_find_item(const cv::Mat& screen, const std::string& name);
  std::optional<Match> _h_find_gather_prompt(const cv::Mat& screen, const std::string& prompt_tpl,
                                             const std::string& glyph_tpl,
                                             int* candidate_count = nullptr);
  bool _h_maximize_gather_quantity(const cv::Mat& screen, const Match& confirm_m);
  std::optional<int> _h_ocr_vitality_remaining(const cv::Mat& screen);
  std::optional<std::pair<int, int>> _h_ocr_gather_vitality(const cv::Mat& screen);
  bool _h_tap(const Match& match, const std::string& name);
  bool _h_click(const cv::Mat& screen, const std::optional<std::string>& name,
                std::map<std::string, double>& cooldowns, const std::string& key, double delay,
                const std::string& label);

  std::string foreground_package();
  bool game_in_foreground();
  void _handle_not_game_foreground(const std::string& pkg);
  void tap(const Match& match);
  std::optional<Match> find_any(const cv::Mat& screen, const std::vector<std::string>& names);
  std::optional<Match> _find(const cv::Mat& screen, const std::string& name);
  void _reset_popup_repeat();
  bool _same_popup_spot(const std::string& name, const Match& m);
  std::optional<Match> handle_item_quantity(const cv::Mat& screen);

  HarvestDevice& device_;
  HarvestVision& vision_;
  Config cfg_;
  HarvestVision& harvest_vision_;
  HarvestConfig hcfg_;
  StatusCallback status_cb_;
  HarvestOcr* ocr_ = nullptr;

  std::vector<std::string> missing_warned_;
  int cycles_ = 0;
  bool running_ = false;
  bool stop_requested_ = false;
  bool vitality_exhausted_ = false;

  // RagnarokBot state used by the shared safety helpers.
  std::vector<std::string> popup_templates_;
  bool brave_proceed_pressed_ = false;
  bool brave_cancel_state_seen_ = false;
  double brave_proceed_guard_until_ = 0.0;
  std::optional<std::string> popup_repeat_name_;
  std::optional<std::pair<int, int>> popup_repeat_pos_;
  int popup_repeat_count_ = 0;
  bool popup_repeat_warned_ = false;
  bool item_qty_maxed_ = false;
  double item_qty_guard_until_ = 0.0;
  std::optional<std::string> fg_warn_key_;
  double fg_launch_after_ = 0.0;
};

}  // namespace hail_hydra
