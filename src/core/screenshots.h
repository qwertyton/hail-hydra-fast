#pragma once

#include "core/config.h"
#include "core/logging.h"

namespace hail_hydra {

// Port of bot.py prune_screenshots(): deletes oldest files in cfg.screenshots_path()
// beyond screenshots_max_files and older than screenshots_max_age_days.
// Skips ".gitkeep". When log != nullptr the log message goes to log->info("bot", ...),
// otherwise it is printed to stdout (Python print).
int prune_screenshots(const Config& cfg, Logger* log = nullptr);

struct ScreenshotFolderStats {
  int count = 0;
  double total_mb = 0.0;
};

// Counts regular files except .gitkeep and sums their size (for CLI clean).
ScreenshotFolderStats screenshot_folder_stats(const std::filesystem::path& folder);

}  // namespace hail_hydra
