#include "core/paths.h"

#include "core/utf8.h"

#include <windows.h>

#include <mutex>

namespace hail_hydra {

namespace {

std::mutex g_root_mutex;
std::filesystem::path g_root_override;

std::filesystem::path compute_exe_dir() {
  std::wstring buf(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0) return std::filesystem::current_path();
    if (n < buf.size()) {
      buf.resize(n);
      break;
    }
    buf.resize(buf.size() * 2);
  }
  return std::filesystem::path(buf).parent_path();
}

}  // namespace

std::filesystem::path app_root() {
  std::lock_guard<std::mutex> lock(g_root_mutex);
  if (!g_root_override.empty()) return g_root_override;
  static const std::filesystem::path exe_dir = compute_exe_dir();
  return exe_dir;
}

void set_app_root_for_tests(const std::filesystem::path& root) {
  std::lock_guard<std::mutex> lock(g_root_mutex);
  g_root_override = root;
}

std::filesystem::path config_path() { return app_root() / L"config.json"; }
std::filesystem::path state_path() { return app_root() / L"state.json"; }
std::filesystem::path accounts_txt_path() { return app_root() / L"accounts.txt"; }
std::filesystem::path accounts_json_path() { return app_root() / L"accounts.json"; }
std::filesystem::path harvest_dir() { return app_root() / L"modes" / L"harvest"; }
std::filesystem::path harvest_config_path() { return harvest_dir() / L"config.json"; }
std::filesystem::path harvest_status_path() { return harvest_dir() / L"status.json"; }
std::filesystem::path harvest_stop_flag_path() { return harvest_dir() / L"stop.flag"; }
std::filesystem::path harvest_pid_path() { return harvest_dir() / L"worker.pid"; }
std::filesystem::path harvest_accounts_txt_path() { return harvest_dir() / L"accounts.txt"; }
std::filesystem::path harvest_accounts_json_path() { return harvest_dir() / L"accounts.json"; }
std::filesystem::path harvest_state_path() { return harvest_dir() / L"state.json"; }

std::filesystem::path resolve_under_root(const std::filesystem::path& value) {
  if (value.is_absolute()) return value;
  return app_root() / value;
}

}  // namespace hail_hydra
