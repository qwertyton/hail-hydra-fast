#pragma once

// Background update checker/downloader for the GUI. Network work runs on a
// worker thread; the UI polls snapshot() and drives confirmation dialogs.

#include "core/update.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace hail_hydra {
namespace gui {

enum class UpdatePhase {
  Idle,
  Checking,
  UpToDate,
  Available,
  Downloading,
  Ready,
  Failed,
};

struct UpdateSnapshot {
  UpdatePhase phase = UpdatePhase::Idle;
  std::string current_version;
  std::string latest_version;
  std::string notes;
  std::string message;
  double progress = 0.0;
  bool has_manifest = false;
  bool manual = false;
  bool can_update = true;
  bool update_in_progress = false;
  std::uint64_t revision = 0;
};

class GuiUpdater {
 public:
  explicit GuiUpdater(std::filesystem::path install_dir);
  ~GuiUpdater();

  GuiUpdater(const GuiUpdater&) = delete;
  GuiUpdater& operator=(const GuiUpdater&) = delete;

  UpdateSnapshot snapshot() const;

  // Starts a background check. Ignored while another operation is active.
  void check(bool manual);
  // Starts downloading the available manifest and leaves the result in Ready.
  // Can also be called after a failed download to retry.
  bool start_download();
  // Launches hail-hydra-updater.exe from the staged payload. The helper waits
  // for gui_pid (and optional worker_pid) before touching the install folder.
  bool launch_helper(DWORD gui_pid, DWORD worker_pid, std::string& error);

  void shutdown();

 private:
  void acquire_workspace();
  void join_worker();
  void run_check();
  void run_download();
  void set_progress(std::uint64_t received, std::uint64_t total);

  std::filesystem::path install_dir_;
  std::filesystem::path work_dir_;
  std::filesystem::path payload_dir_;
  std::string current_version_;

  mutable std::mutex mutex_;
  UpdatePhase phase_ = UpdatePhase::Idle;
  std::string latest_version_;
  std::string notes_;
  std::string message_;
  double progress_ = 0.0;
  bool manual_ = false;
  bool can_update_ = true;
  bool update_in_progress_ = false;
  std::uint64_t revision_ = 0;
  std::optional<UpdateManifest> manifest_;

  std::jthread worker_;
  std::atomic<bool> cancel_{false};
  std::atomic<bool> shutting_down_{false};
  void* lock_handle_ = nullptr;
};

}  // namespace gui
}  // namespace hail_hydra
