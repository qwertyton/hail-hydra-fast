#pragma once

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <string_view>

namespace hail_hydra {

// Python bot/device.py DeviceError(RuntimeError).
class DeviceError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Mirrors _TRANSIENT_ADB_ERRORS + is_transient_adb_error().
inline bool is_transient_adb_error(std::string_view message) {
  static constexpr const char* kMarkers[] = {
      "can't find service",
      "device offline",
      "device not found",
      "error: closed",
      "connection reset",
      "broken pipe",
      "protocol fault",
      "no such device",
      "cannot connect",
  };
  std::string low(message);
  std::transform(low.begin(), low.end(), low.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  for (const char* marker : kMarkers) {
    if (low.find(marker) != std::string::npos) return true;
  }
  return false;
}

}  // namespace hail_hydra
