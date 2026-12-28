#pragma once

#include <filesystem>

namespace hail_hydra {

// ROOT = directory containing the running executable (frozen Python behaviour).
std::filesystem::path app_root();

// Overrides app_root() (used by tests / replay tools). Empty path restores
// the executable directory.
void set_app_root_for_tests(const std::filesystem::path& root);

std::filesystem::path config_path();
std::filesystem::path state_path();
std::filesystem::path accounts_txt_path();
std::filesystem::path accounts_json_path();
std::filesystem::path harvest_dir();  // <root>/modes/harvest
std::filesystem::path harvest_config_path();
std::filesystem::path harvest_status_path();
std::filesystem::path harvest_stop_flag_path();
std::filesystem::path harvest_pid_path();

// Relative paths resolve against app_root(), absolute paths stay untouched.
std::filesystem::path resolve_under_root(const std::filesystem::path& value);

}  // namespace hail_hydra
