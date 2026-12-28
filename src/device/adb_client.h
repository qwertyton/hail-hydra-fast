#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace hail_hydra {

// Minimal ADB server protocol client over Winsock (127.0.0.1:5037 by default).
// One TCP connection per command; thread-safe (no shared socket state).
class AdbClient {
 public:
  // port == 0 -> ANDROID_ADB_SERVER_PORT or 5037.
  explicit AdbClient(std::string host = "127.0.0.1", int port = 0);

  std::string host() const { return host_; }
  int port() const { return port_; }

  // host:devices payload parsed as "serial<TAB>state" lines.
  std::vector<std::pair<std::string, std::string>> devices(double timeout_sec = 30.0);
  std::string connect_device(const std::string& host, int port, double timeout_sec = 15.0);
  std::string disconnect_device(const std::string& host, int port, double timeout_sec = 10.0);

  // shell:<command> -> stdout bytes decoded as UTF-8 (lossy), not stripped.
  std::string shell(const std::string& serial, const std::string& command,
                    double timeout_sec = 20.0);
  // exec:screencap -> raw bytes (16-byte header + pixel data).
  std::string exec_screencap(const std::string& serial, double timeout_sec = 25.0);

  // Best-effort stop flag checked between select() slices (<=100ms).
  void request_stop() { stop_.store(true); }
  void clear_stop() { stop_.store(false); }

 private:
  struct Socket;

  Socket open_connection(double timeout_sec);
  void send_all(Socket& sock, const std::string& data, double deadline_sec);
  void wait_io(Socket& sock, bool want_read, double deadline_sec);
  bool read_more(Socket& sock, double deadline_sec);
  std::string read_exact(Socket& sock, size_t n, double deadline_sec);
  std::string read_to_eof(Socket& sock, double deadline_sec);
  void send_request(Socket& sock, const std::string& request, double deadline_sec);
  void read_status(Socket& sock, double deadline_sec);
  std::string read_payload(Socket& sock, double deadline_sec);
  std::string host_query(const std::string& request, double timeout_sec);
  void transport(Socket& sock, const std::string& serial, double deadline_sec);

  std::string host_;
  int port_;
  std::atomic<bool> stop_{false};
};

}  // namespace hail_hydra
