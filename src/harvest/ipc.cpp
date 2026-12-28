#include "harvest/ipc.h"

#include "core/time_util.h"
#include "core/utf8.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <random>
#include <system_error>

namespace hail_hydra {

namespace {

std::string temp_suffix() {
  static thread_local std::mt19937_64 rng([] {
    std::random_device rd;
    return (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
  }());
  static std::atomic<unsigned long long> counter{0};
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%08llx%04llx",
                static_cast<unsigned long long>(rng() & 0xffffffffULL),
                static_cast<unsigned long long>(counter.fetch_add(1) & 0xffffULL));
  return buf;
}

std::string strip_ws(const std::string& s) {
  const char* ws = " \t\r\n\v\f";
  const size_t first = s.find_first_not_of(ws);
  if (first == std::string::npos) return {};
  const size_t last = s.find_last_not_of(ws);
  return s.substr(first, last - first + 1);
}

}  // namespace

void atomic_write_json(const std::filesystem::path& path, const Json& data) {
  ensure_parent_dir(path);
  const std::filesystem::path dir = path.parent_path();
  const std::string prefix = "." + path_to_utf8(path.stem()) + "_";
  const std::filesystem::path tmp =
      dir / path_from_utf8(prefix + temp_suffix() + ".tmp");
  const std::string content = json_dump_pretty(data);

  FILE* fh = nullptr;
  if (_wfopen_s(&fh, tmp.wstring().c_str(), L"wb") != 0 || fh == nullptr) {
    throw std::runtime_error("cannot create temp file: " + path_to_utf8(tmp));
  }
  bool ok = true;
  if (!content.empty()) {
    ok = std::fwrite(content.data(), 1, content.size(), fh) == content.size();
  }
  if (std::fclose(fh) != 0) ok = false;
  if (!ok) {
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    throw std::runtime_error("cannot write temp file: " + path_to_utf8(tmp));
  }

  DWORD last_error = 0;
  bool replaced = false;
  for (int attempt = 0; attempt < 6; ++attempt) {
    if (MoveFileExW(tmp.wstring().c_str(), path.wstring().c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      replaced = true;
      break;
    }
    last_error = GetLastError();
    if (last_error != ERROR_ACCESS_DENIED && last_error != ERROR_SHARING_VIOLATION &&
        last_error != ERROR_LOCK_VIOLATION) {
      break;
    }
    Sleep(static_cast<DWORD>(50 * (attempt + 1)));
  }
  if (!replaced) {
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    throw std::runtime_error("cannot replace file: " + path_to_utf8(path));
  }
}

std::optional<Json> read_status(const std::filesystem::path& path) {
  try {
    const std::string text = read_file_bytes(path);
    auto parsed = try_parse_json(text);
    if (!parsed || !parsed->is_object()) return std::nullopt;
    return parsed;
  } catch (...) {
    return std::nullopt;
  }
}

void write_status(const std::filesystem::path& path, const Json& payload) {
  Json data = payload.is_object() ? payload : Json::object();
  data["updated_at"] = now_sec();
  try {
    atomic_write_json(path, data);
  } catch (...) {
    // Status is best-effort; never kill the worker because of a transient lock.
  }
}

void request_stop(const HarvestPaths& paths) {
  try {
    Json data = Json::object();
    data["requested_at"] = now_sec();
    const std::string content = data.dump(-1, ' ', false, Json::error_handler_t::replace);
    const std::filesystem::path path = paths.stop_flag();
    ensure_parent_dir(path);
    FILE* fh = nullptr;
    if (_wfopen_s(&fh, path.wstring().c_str(), L"wb") == 0 && fh != nullptr) {
      std::fwrite(content.data(), 1, content.size(), fh);
      std::fclose(fh);
    }
  } catch (...) {
  }
}

void clear_stop(const HarvestPaths& paths) {
  std::error_code ec;
  std::filesystem::remove(paths.stop_flag(), ec);
}

bool stop_requested(const HarvestPaths& paths) {
  std::error_code ec;
  return std::filesystem::exists(paths.stop_flag(), ec);
}

bool pid_alive(std::optional<int> pid) {
  if (!pid || *pid <= 0) return false;
  const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                    static_cast<DWORD>(*pid));
  if (handle == nullptr) return false;
  DWORD code = 0;
  const bool ok = GetExitCodeProcess(handle, &code) != 0;
  CloseHandle(handle);
  if (!ok) return false;
  return code == 259;  // STILL_ACTIVE
}

std::optional<int> read_pid(const std::filesystem::path& path) {
  try {
    const std::string text = strip_ws(read_file_bytes(path));
    if (text.empty()) return std::nullopt;
    const std::string first = text.substr(0, text.find_first_of(" \t\r\n\v\f"));
    if (first.empty()) return std::nullopt;
    size_t idx = 0;
    const int value = std::stoi(first, &idx);
    if (idx != first.size()) return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}

void write_pid(const std::filesystem::path& path, int pid) {
  ensure_parent_dir(path);
  const std::string content = std::to_string(pid) + "\n";
  FILE* fh = nullptr;
  if (_wfopen_s(&fh, path.wstring().c_str(), L"wb") != 0 || fh == nullptr) {
    throw std::runtime_error("cannot write pid file: " + path_to_utf8(path));
  }
  const bool ok = std::fwrite(content.data(), 1, content.size(), fh) == content.size();
  std::fclose(fh);
  if (!ok) throw std::runtime_error("cannot write pid file: " + path_to_utf8(path));
}

void remove_pid(const std::filesystem::path& path, std::optional<int> pid) {
  if (pid) {
    const auto current = read_pid(path);
    if (current && *current != *pid) return;
  }
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

}  // namespace hail_hydra
