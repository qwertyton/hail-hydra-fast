#include "core/utf8.h"

#include <windows.h>
#include <share.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>
#include <stdexcept>
#include <system_error>

namespace hail_hydra {

namespace {

std::runtime_error make_win32_error(const std::string& what, DWORD code) {
  return std::runtime_error(what + " (win32 error " + std::to_string(code) + ": " +
                            std::system_category().message(static_cast<int>(code)) + ")");
}

std::string random_suffix() {
  static thread_local std::mt19937_64 rng([] {
    std::random_device rd;
    return (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
  }());
  static thread_local uint64_t counter = 0;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%08llx%04llx",
                static_cast<unsigned long long>(rng() & 0xffffffffULL),
                static_cast<unsigned long long>(counter++ & 0xffffULL));
  return buf;
}

}  // namespace

std::wstring utf8_to_wide(std::string_view text) {
  if (text.empty()) return {};
  int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring out(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), needed);
  return out;
}

std::string wide_to_utf8(std::wstring_view text) {
  if (text.empty()) return {};
  int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                   nullptr, nullptr);
  if (needed <= 0) return {};
  std::string out(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), needed,
                      nullptr, nullptr);
  return out;
}

std::string utf8_lossy(std::string_view bytes) {
  // Fast path: valid UTF-8 stays untouched.
  if (bytes.empty()) return {};
  std::wstring wide = utf8_to_wide(bytes);
  if (wide.empty()) return std::string(bytes);
  // MultiByteToWideChar with flags=0 replaces invalid sequences with U+FFFD on
  // modern Windows, but detect the case where nothing was converted.
  return wide_to_utf8(wide);
}

std::filesystem::path path_from_utf8(std::string_view text) {
  return std::filesystem::path(utf8_to_wide(text));
}

std::string path_to_utf8(const std::filesystem::path& path) {
  return wide_to_utf8(path.wstring());
}

std::string read_file_bytes(const std::filesystem::path& path) {
  FILE* fh = _wfsopen(path.wstring().c_str(), L"rb", _SH_DENYNO);
  if (fh == nullptr) {
    throw std::runtime_error("cannot open file: " + path_to_utf8(path));
  }
  std::string data;
  char buf[65536];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), fh)) > 0) {
    data.append(buf, n);
  }
  std::fclose(fh);
  return data;
}

std::string read_text_file(const std::filesystem::path& path) {
  std::string data = read_file_bytes(path);
  if (data.size() >= 3 && static_cast<unsigned char>(data[0]) == 0xEF &&
      static_cast<unsigned char>(data[1]) == 0xBB && static_cast<unsigned char>(data[2]) == 0xBF) {
    data.erase(0, 3);
  }
  return data;
}

void ensure_parent_dir(const std::filesystem::path& path) {
  std::error_code ec;
  const auto parent = path.parent_path();
  if (!parent.empty()) {
    std::filesystem::create_directories(parent, ec);
    if (ec) throw make_win32_error("cannot create directory: " + path_to_utf8(parent), ec.value());
  }
}

void write_bytes_atomic(const std::filesystem::path& path,
                        std::string_view bytes,
                        std::string_view tmp_prefix) {
  ensure_parent_dir(path);
  const auto dir = path.parent_path();
  std::string prefix = tmp_prefix.empty() ? ".tmp_" : std::string(tmp_prefix);
  std::filesystem::path tmp = dir / path_from_utf8(prefix + random_suffix() + ".tmp");

  FILE* fh = nullptr;
  if (_wfopen_s(&fh, tmp.wstring().c_str(), L"wb") != 0 || fh == nullptr) {
    throw make_win32_error("cannot create temp file: " + path_to_utf8(tmp), GetLastError());
  }
  bool ok = true;
  if (!bytes.empty()) {
    ok = std::fwrite(bytes.data(), 1, bytes.size(), fh) == bytes.size();
  }
  if (std::fclose(fh) != 0) ok = false;
  if (!ok) {
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    throw std::runtime_error("cannot write temp file: " + path_to_utf8(tmp));
  }

  // os.replace equivalent with PermissionError retry loop.
  DWORD last_error = 0;
  bool replaced = false;
  for (int attempt = 0; attempt < 5; ++attempt) {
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
    Sleep(static_cast<DWORD>(100 * (attempt + 1)));
  }
  if (!replaced) {
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    throw make_win32_error("cannot replace file: " + path_to_utf8(path), last_error);
  }
}

std::string local_time_string(const char* fmt) {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[64];
  std::strftime(buf, sizeof(buf), fmt, &tm);
  return buf;
}

}  // namespace hail_hydra
