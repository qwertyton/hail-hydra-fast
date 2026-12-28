#include "core/screenshots.h"

#include "core/time_util.h"
#include "core/utf8.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <system_error>
#include <vector>

namespace hail_hydra {

namespace {

bool file_time_and_size(const std::filesystem::path& p, double* mtime, std::uint64_t* size) {
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(p.wstring().c_str(), GetFileExInfoStandard, &data)) return false;
  if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return false;
  ULARGE_INTEGER uli;
  uli.HighPart = data.ftLastWriteTime.dwHighDateTime;
  uli.LowPart = data.ftLastWriteTime.dwLowDateTime;
  // FILETIME: 100ns intervals since 1601-01-01 UTC.
  constexpr double kEpochDiffSeconds = 11644473600.0;
  *mtime = static_cast<double>(uli.QuadPart) / 1e7 - kEpochDiffSeconds;
  if (size != nullptr) {
    *size = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
  }
  return true;
}

}  // namespace

int prune_screenshots(const Config& cfg, Logger* log) {
  const auto folder = cfg.screenshots_path();
  struct Entry {
    double mtime;
    std::filesystem::path path;
    std::string name;
  };
  std::vector<Entry> files;
  std::error_code ec;
  if (std::filesystem::is_directory(folder, ec)) {
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end;
         it.increment(ec)) {
      const auto name = it->path().filename();
      const std::string name_utf8 = path_to_utf8(name);
      if (name_utf8 == ".gitkeep") continue;
      double mtime = 0.0;
      if (file_time_and_size(it->path(), &mtime, nullptr)) {
        files.push_back(Entry{mtime, it->path(), name_utf8});
      }
    }
  }
  std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) {
    if (a.mtime != b.mtime) return a.mtime > b.mtime;
    return a.name > b.name;  // Python reverse sort on (mtime, Path)
  });

  const long long days = cfg.screenshots_max_age_days;
  bool has_cutoff = false;
  double cutoff = 0.0;
  if (days > 0) {
    has_cutoff = true;
    cutoff = now_sec() - static_cast<double>(days) * 86400.0;
  }
  const long long keep_ll = cfg.screenshots_max_files < 0 ? 0 : cfg.screenshots_max_files;
  const size_t keep = static_cast<size_t>(keep_ll);
  int removed = 0;
  for (size_t i = 0; i < files.size(); ++i) {
    const bool too_many = i >= keep;
    const bool too_old = has_cutoff && files[i].mtime < cutoff;
    if (too_many || too_old) {
      std::error_code rm_ec;
      if (std::filesystem::remove(files[i].path, rm_ec) && !rm_ec) {
        ++removed;
      }
    }
  }
  if (removed > 0) {
    const std::string msg = "ลบภาพเก่าใน screenshots/ แล้ว " + std::to_string(removed) +
                            " ไฟล์ (เก็บไม่เกิน " + std::to_string(keep_ll) + " ไฟล์ / " +
                            std::to_string(days) + " วัน)";
    if (log != nullptr) {
      log->info("bot", msg);
    } else {
      std::printf("%s\n", msg.c_str());
    }
  }
  return removed;
}

ScreenshotFolderStats screenshot_folder_stats(const std::filesystem::path& folder) {
  ScreenshotFolderStats stats;
  std::error_code ec;
  if (!std::filesystem::is_directory(folder, ec)) return stats;
  std::uint64_t total = 0;
  for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end;
       it.increment(ec)) {
    const std::string name = path_to_utf8(it->path().filename());
    if (name == ".gitkeep") continue;
    double mtime = 0.0;
    std::uint64_t size = 0;
    if (file_time_and_size(it->path(), &mtime, &size)) {
      ++stats.count;
      total += size;
    }
  }
  stats.total_mb = static_cast<double>(total) / (1024.0 * 1024.0);
  return stats;
}

}  // namespace hail_hydra
