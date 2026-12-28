#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

namespace testutil {

struct TempDir {
  std::filesystem::path path;

  TempDir() {
    static std::atomic<int> counter{0};
    const auto base = std::filesystem::temp_directory_path();
    path = base / ("hail_hydra_test_" + std::to_string(static_cast<unsigned long>(GetCurrentProcessId())) +
                   "_" + std::to_string(counter.fetch_add(1)) + "_" +
                   std::to_string(static_cast<unsigned long long>(
                       std::chrono::steady_clock::now().time_since_epoch().count())));
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path);
  }

  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }

  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
};

inline std::filesystem::path fixtures_dir() {
#ifdef HAIL_HYDRA_TESTS_SOURCE_DIR
  return std::filesystem::path(HAIL_HYDRA_TESTS_SOURCE_DIR) / "fixtures";
#else
  return std::filesystem::current_path() / "tests" / "fixtures";
#endif
}

inline std::filesystem::path golden_dir() {
#ifdef HAIL_HYDRA_TESTS_SOURCE_DIR
  return std::filesystem::path(HAIL_HYDRA_TESTS_SOURCE_DIR) / "golden";
#else
  return std::filesystem::current_path() / "tests" / "golden";
#endif
}

}  // namespace testutil
