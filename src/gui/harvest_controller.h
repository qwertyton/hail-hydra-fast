#pragma once

// Port of the non-UI half of modes/harvest/ui.py HarvestTab: form fields,
// config save/load, worker process spawn/poll, status.json + harvest log
// polling and graceful stop. Used by the ImGui Harvest tab and testable
// without a window.

#include "core/json_util.h"
#include "core/logging.h"
#include "gui/dialog_host.h"
#include "gui/settings_form.h"
#include "harvest/ipc.h"
#include "harvest/paths.h"
#include "harvest/settings.h"

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hail_hydra {
namespace gui {

class HarvestController {
 public:
  explicit HarvestController(Logger& logger);
  ~HarvestController();

  HarvestController(const HarvestController&) = delete;
  HarvestController& operator=(const HarvestController&) = delete;

  // Editable form fields (Tk StringVars equivalent).
  HarvestUiFields& fields() { return fields_; }
  const HarvestUiFields& fields() const { return fields_; }

  const HarvestPaths& paths() const { return paths_; }
  const HarvestConfig& config() const { return hcfg_; }
  const std::optional<std::string>& selected_item() const { return selected_; }
  std::string selected_text() const;

  const std::string& status_state() const { return status_state_; }
  std::string status_label() const;
  const std::string& status_message() const { return status_message_; }
  const std::string& log_text() const { return log_text_; }

  bool closed() const { return closed_; }
  bool proc_alive() const;
  bool start_enabled() const;
  bool stop_enabled() const;

  // Selecting a tile persists config immediately (like HarvestTab._select).
  void select_item(const std::string& item_id);

  void on_start(DialogHost& dialogs);
  void on_stop();
  // Extra explicit "save settings" action (keeps Python save-on-select/start).
  bool save_fields(DialogHost& dialogs);

  // Called from the UI loop; polls status.json + log every 500 ms.
  void poll();
  void poll_once();
  void shutdown();
  void clear_log();

 private:
  void load_fields_from_config();
  void set_log(const std::string& text);
  void append_log_line(const std::string& line);
  void set_status(const std::string& state, const std::string& message);
  bool read_fields_into_config(std::string* error);
  void poll_log();
  void close_proc_handle();
  int proc_exit_code() const;

  Logger& logger_;
  HarvestPaths paths_;
  HarvestConfig hcfg_;
  std::optional<std::string> selected_;
  HarvestUiFields fields_;

  std::string status_state_ = "stopped";
  std::string status_message_ = "เลือกไอเทม 1 รายการ แล้วกดเริ่ม Harvest";
  std::string log_text_;

  HANDLE proc_ = nullptr;
  bool has_stop_requested_ = false;
  double stop_requested_at_ = 0.0;
  bool has_term_requested_ = false;
  double term_requested_at_ = 0.0;

  double next_poll_at_ = 0.0;
  bool closed_ = false;
  bool has_log_signature_ = false;
  std::filesystem::path log_signature_path_;
  std::filesystem::file_time_type log_signature_mtime_{};
};

}  // namespace gui
}  // namespace hail_hydra
