#pragma once

#include "core/config.h"
#include "core/json_util.h"
#include "device/adb_client.h"
#include "device/device_error.h"

#include <opencv2/core/mat.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

// Port of bot/device.py MumuDevice. Phase 6 default transport is "auto":
// AdbClient (socket) for shell/exec:screencap/connect/host:devices, falling
// back to adb.exe (process) when the socket path is unavailable/fails.
// "process" keeps the legacy Python behaviour; "socket" never falls back for
// supported commands.
class MumuDevice {
 public:
  explicit MumuDevice(Config cfg, std::optional<std::string> serial = std::nullopt,
                      std::string adb_host = "127.0.0.1", int adb_server_port = 0);

  Config& config() { return cfg_; }
  const Config& config() const { return cfg_; }
  const std::optional<std::string>& serial() const { return serial_; }
  void set_serial(std::optional<std::string> serial) { serial_ = std::move(serial); }

  // ---- low level ----
  std::string manager(const std::vector<std::string>& args, double timeout_sec = 30.0);
  std::string adb(const std::vector<std::string>& args, double timeout_sec = 30.0,
                  bool binary = false);

  // ---- MuMu / ADB connection ----
  Json instance_info();
  std::vector<Json> all_instances();
  void launch(bool wait = true, double timeout_sec = 180.0);
  void shutdown();
  int port();
  std::vector<std::pair<std::string, std::string>> adb_devices();
  std::string connect(double wait_sec = 30.0);
  bool reconnect(double wait_sec = 5.0);
  std::string ensure();

  // ---- shell / input ----
  std::string shell(const std::string& command, double timeout_sec = 20.0);
  void tap(int x, int y);
  void swipe(int x1, int y1, int x2, int y2, int duration_ms = 300);
  void long_press(int x, int y, int duration_ms = 600);
  void key(const std::string& key);
  void input_text(const std::string& text);
  void clear_text();

  // ---- apps / display ----
  std::optional<std::string> resolve_launcher_activity(const std::string& package);
  void start_app(const std::string& package = "");
  std::vector<std::string> list_packages(bool third_party = true);
  std::string current_focus();
  std::string foreground_package();
  std::pair<int, int> wm_size();
  std::pair<int, int> display_size();

  // ---- screenshot ----
  cv::Mat screenshot();

  AdbClient& socket_client() { return socket_client_; }

 private:
  std::string run_command(const std::filesystem::path& exe, const std::vector<std::string>& args,
                          double timeout_sec, bool binary);
  std::string run_text(const std::filesystem::path& exe, const std::vector<std::string>& args,
                       double timeout_sec);
  bool try_socket_command(const std::vector<std::string>& args, double timeout_sec,
                          std::string* out);
  std::string adb_once(const std::vector<std::string>& args, double timeout_sec, bool binary);

  Config cfg_;
  std::optional<std::string> serial_;
  AdbClient socket_client_;
  bool tried_start_server_ = false;
  bool socket_unavailable_ = false;
};

}  // namespace hail_hydra
