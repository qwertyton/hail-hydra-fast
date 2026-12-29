#pragma once

#include <filesystem>

namespace hail_hydra {

// Port of modes/harvest/paths.py HarvestPaths.
struct HarvestPaths {
  std::filesystem::path root;

  static HarvestPaths under(const std::filesystem::path& root_path);
  static HarvestPaths default_paths();

  std::filesystem::path config() const;
  std::filesystem::path status() const;
  std::filesystem::path state() const;
  std::filesystem::path stop_flag() const;
  std::filesystem::path pid_file() const;
  std::filesystem::path templates() const;
  std::filesystem::path icons() const;

  void ensure_dirs() const;
};

HarvestPaths default_paths();

}  // namespace hail_hydra
