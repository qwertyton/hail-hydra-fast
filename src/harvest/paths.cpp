#include "harvest/paths.h"

#include "core/paths.h"
#include "core/utf8.h"

#include <stdexcept>
#include <system_error>

namespace hail_hydra {

HarvestPaths HarvestPaths::under(const std::filesystem::path& root_path) {
  HarvestPaths p;
  p.root = root_path;
  return p;
}

HarvestPaths HarvestPaths::default_paths() {
  return HarvestPaths{harvest_dir()};
}

std::filesystem::path HarvestPaths::config() const { return root / L"config.json"; }
std::filesystem::path HarvestPaths::status() const { return root / L"status.json"; }
std::filesystem::path HarvestPaths::state() const { return root / L"state.json"; }
std::filesystem::path HarvestPaths::stop_flag() const { return root / L"stop.flag"; }
std::filesystem::path HarvestPaths::pid_file() const { return root / L"worker.pid"; }
std::filesystem::path HarvestPaths::templates() const { return root / L"templates"; }
std::filesystem::path HarvestPaths::icons() const { return root / L"icons"; }

void HarvestPaths::ensure_dirs() const {
  for (const auto& dir : {root, templates(), icons()}) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) throw std::runtime_error("cannot create directory: " + path_to_utf8(dir));
  }
}

HarvestPaths default_paths() { return HarvestPaths::default_paths(); }

}  // namespace hail_hydra
