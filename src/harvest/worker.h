#pragma once

#include "core/json_util.h"
#include "harvest/paths.h"
#include "harvest/settings.h"

#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace hail_hydra {

// Port of modes/harvest/worker.py _StatusWriter.
class StatusWriter {
 public:
  explicit StatusWriter(const HarvestPaths& paths);
  ~StatusWriter();

  StatusWriter(const StatusWriter&) = delete;
  StatusWriter& operator=(const StatusWriter&) = delete;

  // Python update(**changes): `changes` is the keyword-argument mapping.
  void update(const Json& changes);

  void start();
  void stop();

 private:
  void heartbeat_loop();

  HarvestPaths paths_;
  std::mutex mutex_;
  std::condition_variable cv_;
  bool stop_requested_ = false;
  Json data_;
  std::thread thread_;
};

// Python worker.py setup_logging(paths): appends logs/harvest_YYYYMMDD.log
// under Config.load().logs_path and echoes to stdout.
void setup_harvest_logging(const HarvestPaths& paths);

// Port of harvest_worker.py / modes.harvest.worker argparse surface.
struct HarvestWorkerArgs {
  std::optional<int> instance;
  std::optional<int> adb_port;
  std::optional<std::string> item;
  std::optional<int> max_cycles;
  bool continuous = false;
  std::optional<std::string> config;
  bool dry_run = false;
};

// Python main() overrides after load_config() (note: --max-cycles without
// --continuous forces continuous=False).
void apply_worker_overrides(HarvestConfig& hcfg, const HarvestWorkerArgs& args);

// Full harvest worker entry point; returns process exit code (0/1/2/3).
int worker_main(const std::vector<std::string>& argv);

}  // namespace hail_hydra
