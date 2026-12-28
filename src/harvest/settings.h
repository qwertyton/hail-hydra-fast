#pragma once

#include "core/json_util.h"

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

Json default_nav_templates();

// Port of modes/harvest/settings.py HarvestConfig (exact defaults + coercion).
struct HarvestConfig {
  int instance = 1;
  std::optional<int> adb_port;
  std::optional<std::string> selected_item;
  bool continuous = true;
  int max_cycles = 1;

  double detect_interval = 0.8;
  double start_cooldown = 3.0;
  double item_tap_delay = 1.2;
  double nav_delay = 2.5;
  double confirm_delay = 1.5;

  Json nav_templates = default_nav_templates();
  std::vector<std::string> stop_templates;

  Json to_json() const;
  static HarvestConfig from_json(const Json& data);
};

// path empty => default_paths().config.
HarvestConfig load_config(const std::filesystem::path& path = {});
std::filesystem::path save_config(const HarvestConfig& cfg, const std::filesystem::path& path = {});

std::optional<std::string> nav_template_name(
    const HarvestConfig& cfg, const std::string& kind,
    const std::optional<std::string>& category = std::nullopt);
std::optional<std::string> item_template_name(const HarvestConfig& cfg);
std::pair<bool, std::string> require_valid_selection(const HarvestConfig& cfg);

std::vector<std::string> required_templates(const HarvestConfig& cfg);
std::vector<std::string> optional_templates(const HarvestConfig& cfg);
std::vector<std::string> missing_templates(const HarvestConfig& cfg,
                                           const std::filesystem::path& templates_dir,
                                           bool include_optional = false);

}  // namespace hail_hydra
