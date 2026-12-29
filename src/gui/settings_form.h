#pragma once

// Pure (non-UI) logic extracted from gui.py and modes/harvest/ui.py so the
// behaviour can be unit-tested without ImGui / Win32 (SPEC.md 3.8, 8 Phase 5).

#include "core/accounts.h"
#include "core/config.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "harvest/settings.h"

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace hail_hydra {
namespace gui {

// Python ValueError equivalent for settings_from_values / form validation.
class SettingsError : public std::invalid_argument {
 public:
  using std::invalid_argument::invalid_argument;
};

// ---- settings form (gui.py SETTINGS_SPEC / values_from_config / settings_from_values)

struct SettingSpec {
  std::string key;
  std::string label;
  std::string kind;   // str | int | opt_int | float | point | list
  std::string group;  // conn | game | paths | speed | adv | tuning
};

const std::vector<SettingSpec>& settings_spec();
const SettingSpec* setting_spec_by_key(const std::string& key);
std::vector<std::string> settings_group_keys(const std::string& group);
std::string settings_group_title(const std::string& group);
// Group order used by the settings tab: left column / right column.
const std::vector<std::string>& settings_left_groups();
const std::vector<std::string>& settings_right_groups();

std::string py_float_str(double value);
std::string py_str_json(const Json& value);

// values_from_config(cfg): every field converted to the text shown in the form.
std::map<std::string, std::string> values_from_config(const Config& cfg);
// settings_from_values(values, base): validates and returns a new Config.
// Throws SettingsError with the exact Thai messages from gui.py.
Config settings_from_values(const std::map<std::string, std::string>& values,
                            const Config& base = Config());

// ---- package scan helpers

struct PackageCandidate {
  std::string name;
  bool is_current = false;
  bool is_foreground = false;
};

// Filters scanned packages by a case-insensitive substring query and orders
// the foreground package first, then the currently configured package, then
// the remaining names alphabetically.
std::vector<PackageCandidate> package_scan_candidates(
    const std::vector<std::string>& packages, const std::string& current_package,
    const std::string& foreground_package, const std::string& query);

// ---- accounts helpers (gui.py accounts tab / dialogs)

struct AccountEditResult {
  bool ok = false;
  Account account;
  std::string error;
};

// Port of _account_dialog on_ok validation (trim, required id/pass, no comma).
AccountEditResult validate_account_edit(const std::optional<Account>& existing,
                                        const std::string& id_raw,
                                        const std::string& password_raw,
                                        const std::string& note_raw);

std::string account_status_text(bool done);
std::vector<std::string> switch_combo_labels(const std::vector<Account>& accounts);
int default_switch_index(const std::vector<Account>& accounts,
                         const std::set<std::string>& done_ids);
std::string accounts_display_path(const std::filesystem::path& accounts_path);
std::string accounts_header_text(const std::filesystem::path& accounts_path, bool file_exists,
                                 size_t count);
std::string accounts_dirty_text(bool dirty);
bool all_accounts_are_examples(const std::vector<Account>& accounts);
std::optional<int> parse_run_cycles(const std::string& raw);

// ---- log colours / line formatting

enum class LogTag { Info, Warning, Error };

LogTag log_tag_for_level(LogLevel level);
LogTag log_tag_for_message(const std::string& message);
const char* log_tag_hex(LogTag tag);

struct DisplayLogLine {
  LogTag tag = LogTag::Info;
  std::string text;
};

// QueueLogHandler formatter: "HH:MM:SS  LEVEL    message" plus tag colour.
DisplayLogLine format_gui_log_line(LogLevel level, const std::string& raw_line);
// For harvest_*.log lines (already "YYYY-MM-DD HH:MM:SS LEVEL name message").
DisplayLogLine format_log_message_line(const std::string& line);

// ---- state / status text helpers

std::string screen_label(const std::string& screen);
std::string current_account_text(int current_index, const std::string& current_id);
std::string progress_text(size_t done_now, size_t total);
std::string format_elapsed(double seconds);

struct BadgeStyle {
  std::string label;
  std::string bg_hex;
  std::string fg_hex;
};

BadgeStyle bot_status_badge(bool running, bool stopping);
BadgeStyle harvest_state_badge(const std::string& state);

// ---- asset / icon / log helpers

std::filesystem::path asset_path(const std::string& filename);
std::vector<std::filesystem::path> harvest_icon_candidates(const std::string& rel,
                                                           const std::filesystem::path& root);
std::filesystem::path harvest_icon_path(const std::string& rel,
                                        const std::filesystem::path& root = {});
std::optional<std::filesystem::path> latest_harvest_log(const std::filesystem::path& logs_dir);
std::vector<std::string> split_log_lines(const std::string& text);
std::vector<std::string> tail_lines(const std::string& text, size_t max_lines);

// ---- tools pure helpers

std::string format_info_label(const std::string& label, const std::string& value);
std::string format_info_label_error(const std::string& label, const std::string& error);

struct CleanScreenshotsResult {
  int removed = 0;
  int left = 0;
};
CleanScreenshotsResult clean_all_screenshots(const std::filesystem::path& folder);

// ---- harvest tab pure logic (modes/harvest/ui.py)

struct HarvestUiFields {
  std::string instance = "1";
  std::string adb_port;
  std::string run_mode = "continuous";  // continuous | cycles
  std::string cycles = "1";
  std::string detect_interval = "0.8";
  std::string start_cooldown = "3.0";
  std::string item_tap_delay = "1.2";
  std::string nav_delay = "2.5";
  std::string confirm_delay = "1.5";
};

HarvestUiFields harvest_ui_fields_from_config(const HarvestConfig& cfg);
// Port of HarvestTab._read_ui_into_config (+ timing fields). Returns Thai error
// message or nullopt on success. Does not touch selected_item.
std::optional<std::string> apply_harvest_ui_fields(HarvestConfig& cfg,
                                                   const HarvestUiFields& fields);

struct HarvestStatusView {
  std::string state;
  std::string message;
};

HarvestStatusView harvest_status_view(const Json& status);

// ---- small parsing helpers shared with tests

std::string strip_ws(const std::string& s);
std::optional<long long> parse_py_int64(const std::string& raw);
std::optional<double> parse_py_float(const std::string& raw);

}  // namespace gui
}  // namespace hail_hydra
