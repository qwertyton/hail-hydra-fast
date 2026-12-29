#pragma once

// Non-UI core of the GUI application: worker threads, event queue, accounts
// editing/saving, settings form state, tool actions, preview handoff and
// status/state summaries. Ported from gui.py HailHydraApp logic so the flow
// can be exercised by tests without Tk/ImGui (SPEC.md 3.8 / 8).

#include "core/accounts.h"
#include "core/config.h"
#include "core/logging.h"
#include "gui/dialog_host.h"
#include "gui/settings_form.h"

#include <opencv2/core/mat.hpp>

#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace hail_hydra {
namespace gui {

class HarvestController;

enum class GuiStatus { Idle, Running, Stopping };

// Quest and Harvest each own separate accounts and state files. Quest keeps
// <root>/accounts.* + <root>/state.json; Harvest uses modes/harvest/*.
enum class GuiMode { Quest, Harvest };

struct GuiLogLine {
  LogTag tag = LogTag::Info;
  std::string text;
};

struct ToolOutcome {
  bool ok = false;
  std::string message;
};

struct PackageScanResult {
  bool ok = false;
  std::vector<std::string> packages;
  std::string foreground;
  std::string message;
};

// Wrapper around a running bot (RagnarokBot in production, fake in tests).
class IBotControl {
 public:
  virtual ~IBotControl() = default;
  virtual bool start_account_switch(int target_index, const std::string& reason) = 0;
  virtual void run_loop(const std::string& task, std::optional<int> max_cycles) = 0;
  virtual void request_stop() = 0;
};

struct BotCallbacks {
  std::function<bool()> cancel_requested;
  std::function<void(const std::string&)> set_phase;
  std::function<void(std::shared_ptr<IBotControl>)> set_active_bot;
};

// Runs the whole flow of gui.py _run_bot on the worker thread.
class BotRunBackend {
 public:
  virtual ~BotRunBackend() = default;
  virtual void run(const Config& cfg, const std::string& task, std::optional<int> max_cycles,
                   std::optional<int> switch_index, Logger& logger,
                   const BotCallbacks& callbacks) = 0;
};

// Tool actions from the Tools tab (info/launch/start_game/screenshot).
class ToolBackend {
 public:
  virtual ~ToolBackend() = default;
  virtual ToolOutcome info(const Config& cfg) = 0;
  virtual ToolOutcome launch(const Config& cfg) = 0;
  virtual ToolOutcome start_game(const Config& cfg) = 0;
  virtual ToolOutcome screenshot(const Config& cfg, Logger& logger) = 0;
  virtual PackageScanResult scan_packages(const Config& cfg) = 0;
};

std::shared_ptr<BotRunBackend> make_real_bot_backend();
std::shared_ptr<ToolBackend> make_real_tool_backend();

class GuiCore : public std::enable_shared_from_this<GuiCore> {
 public:
  // Throws std::runtime_error if config.json cannot be loaded (like Python
  // HailHydraApp.__init__ -> main()).
  GuiCore(DialogHost& dialogs, std::shared_ptr<BotRunBackend> bot_backend = nullptr,
          std::shared_ptr<ToolBackend> tool_backend = nullptr);
  ~GuiCore();

  GuiCore(const GuiCore&) = delete;
  GuiCore& operator=(const GuiCore&) = delete;

  Logger& logger() { return logger_; }
  HarvestController& harvest();
  const HarvestController& harvest() const;
  int instance() const { return instance_; }

  // ---- UI loop hooks (UI thread) ----
  void poll_queue(DialogHost& dialogs);
  void tick();

  // ---- status / controls ----
  GuiStatus status() const { return status_; }
  bool tool_busy() const { return tool_busy_; }
  bool scan_busy() const { return scan_busy_; }
  bool free() const { return status_ == GuiStatus::Idle && !tool_busy_ && !scan_busy_; }
  bool worker_alive() const { return worker_running_.load(); }
  void set_phase_ui(const std::string& phase) { phase_ = phase; }
  const std::string& phase() const { return phase_; }
  std::string elapsed_text() const;

  bool start_enabled() const { return free(); }
  bool stop_enabled() const { return status_ == GuiStatus::Running; }
  bool acc_buttons_enabled() const { return free(); }
  bool tool_buttons_enabled() const { return free(); }
  bool switch_combo_enabled() const { return free() && !accounts_.empty(); }
  bool cycles_enabled() const { return free() && run_mode_ == "cycles"; }
  bool run_mode_enabled() const { return free(); }
  bool settings_save_enabled() const { return free(); }
  bool settings_reset_enabled() const { return free(); }
  bool tools_available() const { return free(); }

  int pending_tab() const { return pending_tab_; }
  void clear_pending_tab() { pending_tab_ = -1; }

  // ---- log / tool result ----
  const std::vector<GuiLogLine>& log_lines() const { return log_lines_; }
  void clear_log() { log_lines_.clear(); }
  const std::string& tool_result() const { return tool_result_; }

  // ---- run controls ----
  const std::string& run_mode() const { return run_mode_; }
  void set_run_mode(const std::string& mode) { run_mode_ = mode; }
  const std::string& cycles_text() const { return cycles_text_; }
  void set_cycles_text(const std::string& text) { cycles_text_ = text; }

  void on_start(DialogHost& dialogs);
  void on_stop();
  bool confirm_close_accounts(DialogHost& dialogs);

  // ---- mode isolation (Quest vs Harvest accounts/state) ----
  GuiMode mode() const { return mode_; }
  bool harvest_mode() const { return mode_ == GuiMode::Harvest; }
  void set_mode(GuiMode mode, DialogHost& dialogs);
  std::filesystem::path active_state_path() const;

  // ---- accounts ----
  const std::vector<Account>& accounts() const { return accounts_; }
  const std::filesystem::path& accounts_path() const { return accounts_path_; }
  bool accounts_dirty() const { return accounts_dirty_; }
  const std::set<std::string>& done_ids() const { return done_ids_; }
  std::string accounts_header_text() const;
  std::string accounts_dirty_text() const;
  std::string switch_combo_text() const;

  bool load_accounts_from_disk(DialogHost& dialogs, bool notify);
  bool save_accounts_disk(DialogHost& dialogs);
  bool on_account_save(DialogHost& dialogs);
  void on_account_reload(DialogHost& dialogs);
  void on_account_notepad(DialogHost& dialogs);
  void add_account(const Account& account);
  void edit_account(int index, const Account& account);
  void delete_account(int index);
  void move_account(int index, int delta);

  int switch_index() const { return switch_index_; }
  void set_switch_index(int index);
  void refresh_switch_combo();

  // ---- settings ----
  std::map<std::string, std::string>& setting_values() { return setting_values_; }
  const std::map<std::string, std::string>& setting_values() const { return setting_values_; }
  const std::string& settings_status() const { return settings_status_; }
  void fill_settings_fields(const Config& cfg);
  void on_settings_save(DialogHost& dialogs);
  void on_settings_reset(DialogHost& dialogs);

  // ---- package scan ----
  bool scan_packages_enabled() const { return free(); }
  const PackageScanResult& scan_result() const { return scan_result_; }
  bool scan_result_ready() const { return scan_result_ready_; }
  void consume_scan_result() { scan_result_ready_ = false; }
  void on_scan_packages(DialogHost& dialogs);

  // ---- tools ----
  void on_tool_info(DialogHost& dialogs);
  void on_tool_launch(DialogHost& dialogs);
  void on_tool_start_game(DialogHost& dialogs);
  void on_tool_screenshot(DialogHost& dialogs);
  void on_tool_open_screenshots(DialogHost& dialogs);
  void on_tool_clean_screenshots(DialogHost& dialogs);
  void on_tool_reset_state(DialogHost& dialogs);
  void on_tool_switch_account(DialogHost& dialogs);

  // ---- state summary ----
  void refresh_state_ui();
  const std::string& state_current() const { return state_current_; }
  const std::string& state_progress() const { return state_progress_; }
  const std::string& state_step() const { return state_step_; }

  // ---- shutdown ----
  void stop_notepad_threads();
  // Joins finished threads, detaches still-running ones (returns true if any
  // thread was detached so the caller should exit without static teardown).
  bool detach_remaining_threads();

 private:
  enum class EventKind { Log, Phase, Error, Finished, ToolDone, ScanDone, NotepadClosed };
  struct GuiEvent {
    EventKind kind = EventKind::Log;
    LogLevel level = LogLevel::Info;
    std::string text;
    std::string label;
    ToolOutcome outcome;
    PackageScanResult scan;
  };

  void push_event(GuiEvent event);
  void push_phase(const std::string& phase);
  void push_error(const std::string& message);
  void append_log(const DisplayLogLine& line);
  void on_bot_finished();
  void on_tool_done(DialogHost& dialogs, const std::string& label, const ToolOutcome& outcome);
  bool ensure_accounts_saved(DialogHost& dialogs);
  bool can_edit_accounts(DialogHost& dialogs);
  void start_bot(const Config& cfg, std::optional<int> max_cycles,
                 std::optional<int> switch_index);
  void start_tool(const std::string& label,
                  std::function<ToolOutcome(Logger& logger)> fn);
  void after_accounts_changed();
  void spawn_notepad(const std::filesystem::path& path, DialogHost& dialogs);

  std::shared_ptr<BotRunBackend> bot_backend_;
  std::shared_ptr<ToolBackend> tool_backend_;
  Logger logger_;
  std::unique_ptr<HarvestController> harvest_;

  std::mutex queue_mutex_;
  std::deque<GuiEvent> queue_;

  std::mutex bot_mutex_;
  std::shared_ptr<IBotControl> active_bot_;
  std::shared_ptr<std::atomic<bool>> cancel_;
  std::atomic<bool> worker_running_{false};
  std::jthread worker_thread_;
  std::jthread tool_thread_;
  std::jthread scan_thread_;
  std::vector<std::jthread> notepad_threads_;

  GuiStatus status_ = GuiStatus::Idle;
  bool tool_busy_ = false;
  bool scan_busy_ = false;
  PackageScanResult scan_result_;
  bool scan_result_ready_ = false;
  std::optional<double> run_started_;
  double last_tick_time_ = 0.0;
  std::string phase_ = "พร้อมเริ่ม";
  std::vector<GuiLogLine> log_lines_;
  std::string tool_result_;
  int instance_ = 0;
  std::string settings_status_ = "แก้ไขได้เมื่อบอทหยุด • ค่าที่บันทึกมีผลเมื่อเริ่มบอทรอบถัดไป";
  std::map<std::string, std::string> setting_values_;
  std::string run_mode_ = "continuous";
  std::string cycles_text_ = "1";

  GuiMode mode_ = GuiMode::Quest;
  std::filesystem::path active_accounts_txt_path() const;
  std::vector<Account> accounts_;
  std::filesystem::path accounts_path_;
  bool accounts_dirty_ = false;
  std::set<std::string> done_ids_;
  int switch_index_ = -1;

  std::string state_current_ = "—";
  std::string state_progress_ = "—";
  std::string state_step_ = "—";
  int pending_tab_ = -1;
};

}  // namespace gui
}  // namespace hail_hydra
