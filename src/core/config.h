#pragma once

#include "core/json_util.h"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hail_hydra {

// Mirrors bot/config.py Config (all fields + defaults identical), plus the
// optional Phase 6 tuning keys from SPEC.md section 5. Defaults for the tuning
// keys are the Phase 0-5 "legacy behaviour" values.
struct Config {
  std::string mumu_dir = R"(C:\Program Files\Netease\MuMuPlayer)";
  int instance = 0;
  std::optional<int> adb_port;
  std::string package = "com.ggv.roworldsea.aos";
  std::string server_name = "Stormy Knight";
  std::vector<std::string> server_tabs = {"Prontera", "Morroc", "Geffen"};
  std::string templates_dir = "templates";
  std::string screenshots_dir = "screenshots";
  std::string logs_dir = "logs";
  double match_threshold = 0.82;
  double delay_min = 0.25;
  double delay_max = 0.6;
  double sleep_scale = 0.4;
  double check_interval = 0.3;
  double stuck_timeout = 60.0;
  std::array<int, 2> quest_click_point = {230, 285};
  double quest_click_interval = 2.5;
  std::array<int, 2> dialogue_skip_point = {1495, 40};
  int screenshots_max_files = 200;
  int screenshots_max_age_days = 7;

  // SPEC.md section 5 optional keys. Phase 6 target defaults: socket ADB with
  // process fallback, automatic batch matching + frame cache/preload, WinRT OCR
  // with PowerShell fallback, foreground cache still off. Legacy behaviour is
  // selectable via "process" / match_threads=1 / "powershell".
  std::string adb_transport = "auto";     // "auto" | "socket" | "process"
  int foreground_cache_ms = 0;
  int match_threads = 0;                  // 0 = auto, 1 = serial/legacy, >1 = workers
  std::string ocr_backend = "auto";       // "auto" | "winrt" | "powershell"

  // Missing file -> defaults. Unknown keys ignored; UTF-8 BOM supported.
  static Config load(const std::filesystem::path& path = {});
  static Config from_json(const Json& data);

  // Atomic save; preserves unknown keys already present in the file.
  std::filesystem::path save(const std::filesystem::path& path = {}) const;

  Json to_json() const;

  std::filesystem::path mumu_path() const;
  std::filesystem::path adb_path() const;
  std::filesystem::path manager_path() const;
  std::filesystem::path templates_path() const;
  std::filesystem::path screenshots_path() const;
  std::filesystem::path logs_path() const;
};

// Python bot/config.py find_exe(): search nx_main, shell,
// sorted nx_device/*/shell, sorted */shell, then recursive fallback.
std::optional<std::filesystem::path> find_exe(const std::filesystem::path& mumu_dir,
                                              const std::vector<std::string>& names);

}  // namespace hail_hydra
