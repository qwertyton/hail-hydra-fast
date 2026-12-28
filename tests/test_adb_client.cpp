#include <doctest/doctest.h>

#include "core/config.h"
#include "core/utf8.h"
#include "device/adb_client.h"
#include "device/device_error.h"
#include "device/mumu_device.h"
#include "device/win_process.h"
#include "test_utils.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace hail_hydra;

namespace {

void ensure_wsa() {
  static std::once_flag once;
  std::call_once(once, [] {
    WSADATA data{};
    WSAStartup(MAKEWORD(2, 2), &data);
  });
}

void test_sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

std::string hex4(size_t n) {
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%04x", static_cast<unsigned>(n & 0xffff));
  return buf;
}

std::string ok_reply(const std::string& payload = "") {
  return "OKAY" + hex4(payload.size()) + payload;
}

std::string fail_reply(const std::string& message) {
  return "FAIL" + hex4(message.size()) + message;
}

bool send_all_sock(SOCKET s, const std::string& data) {
  size_t sent = 0;
  while (sent < data.size()) {
    const int n = send(s, data.data() + sent, static_cast<int>(data.size() - sent), 0);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

bool recv_exact(SOCKET s, size_t n, std::string* out) {
  out->clear();
  char buf[4096];
  while (out->size() < n) {
    const int want = static_cast<int>(std::min<size_t>(sizeof(buf), n - out->size()));
    const int got = recv(s, buf, want, 0);
    if (got <= 0) return false;
    out->append(buf, static_cast<size_t>(got));
  }
  return true;
}

bool read_request(SOCKET s, std::string* out) {
  std::string header;
  if (!recv_exact(s, 4, &header)) return false;
  size_t len = 0;
  for (char c : header) {
    len = (len << 4) | static_cast<size_t>(std::isdigit(static_cast<unsigned char>(c))
                                               ? c - '0'
                                               : (std::tolower(static_cast<unsigned char>(c)) - 'a' + 10));
  }
  return recv_exact(s, len, out);
}

class FakeAdbServer {
 public:
  using Handler = std::function<void(SOCKET, int)>;

  explicit FakeAdbServer(Handler handler) : handler_(std::move(handler)) {
    ensure_wsa();
    listen_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    REQUIRE(listen_ != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    REQUIRE(bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    REQUIRE(listen(listen_, SOMAXCONN) == 0);
    int len = sizeof(addr);
    getsockname(listen_, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    thread_ = std::thread([this] { serve(); });
  }

  ~FakeAdbServer() {
    stop_.store(true);
    SOCKET wake = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (wake != INVALID_SOCKET) {
      sockaddr_in addr{};
      addr.sin_family = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      addr.sin_port = htons(static_cast<u_short>(port_));
      connect(wake, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
      closesocket(wake);
    }
    if (thread_.joinable()) thread_.join();
    closesocket(listen_);
  }

  int port() const { return port_; }

  std::vector<std::string> requests() {
    std::lock_guard<std::mutex> lock(mutex_);
    return requests_;
  }

 private:
  void serve() {
    int index = 0;
    while (true) {
      SOCKET s = accept(listen_, nullptr, nullptr);
      if (s == INVALID_SOCKET) {
        if (stop_.load()) break;
        continue;
      }
      if (stop_.load()) {
        closesocket(s);
        break;
      }
      try {
        handler_(s, index++);
      } catch (...) {
      }
      closesocket(s);
    }
  }

  Handler handler_;
  SOCKET listen_ = INVALID_SOCKET;
  int port_ = 0;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::mutex mutex_;
  std::vector<std::string> requests_;
};

std::mutex g_log_mutex;
std::vector<std::string> g_requests;

void record_request(SOCKET s) {
  std::string req;
  if (!read_request(s, &req)) return;
  std::lock_guard<std::mutex> lock(g_log_mutex);
  g_requests.push_back(req);
}

std::vector<std::string> take_requests() {
  std::lock_guard<std::mutex> lock(g_log_mutex);
  auto out = g_requests;
  g_requests.clear();
  return out;
}

}  // namespace

TEST_CASE("is_transient_adb_error matches Python markers") {
  for (const char* msg : {"cmd: Can't find service: input", "device offline", "DEVICE NOT FOUND",
                          "error: closed", "Connection reset by peer", "broken pipe",
                          "protocol fault (couldn't read status)", "no such device",
                          "cannot connect to daemon"}) {
    CAPTURE(msg);
    CHECK(is_transient_adb_error(msg));
  }
  CHECK_FALSE(is_transient_adb_error("device unauthorized"));
  CHECK_FALSE(is_transient_adb_error(""));
}

TEST_CASE("AdbClient host:devices with fragmented response and request framing") {
  take_requests();
  FakeAdbServer server([](SOCKET s, int) {
    record_request(s);
    const std::string resp = ok_reply("serial1\tdevice\nemulator-5554\toffline\n");
    for (char c : resp) {
      send(s, &c, 1, 0);
      test_sleep_ms(1);
    }
  });
  AdbClient client("127.0.0.1", server.port());
  const auto devices = client.devices();
  REQUIRE(devices.size() == 2);
  CHECK(devices[0].first == "serial1");
  CHECK(devices[0].second == "device");
  CHECK(devices[1].first == "emulator-5554");
  CHECK(devices[1].second == "offline");
  CHECK((take_requests() == std::vector<std::string>{"host:devices"}));
}

TEST_CASE("AdbClient shell protocol and exec:screencap binary payload") {
  take_requests();
  FakeAdbServer server([](SOCKET s, int index) {
    if (index == 0) {
      record_request(s);
      send_all_sock(s, "OKAY");  // transport OKAY has no payload
      record_request(s);
      send_all_sock(s, "OKAY");
      send_all_sock(s, "hello\r\nworld\r\n");
    } else {
      record_request(s);
      send_all_sock(s, "OKAY");
      record_request(s);
      send_all_sock(s, "OKAY");
      // Binary header + payload, sent in two chunks.
      std::string raw;
      raw.append("\x00\x01\x02\x03", 4);
      raw.append("\xff\xfe\x00\x80", 4);
      raw.append(1024, '\x7f');
      send_all_sock(s, raw.substr(0, 500));
      test_sleep_ms(5);
      send_all_sock(s, raw.substr(500));
    }
  });
  AdbClient client("127.0.0.1", server.port());
  const std::string shell_out = client.shell("serial1", "echo hi");
  CHECK(shell_out == "hello\r\nworld\r\n");

  const std::string raw = client.exec_screencap("serial1");
  REQUIRE(raw.size() == 8 + 1024);
  CHECK(raw.substr(0, 8) == std::string("\x00\x01\x02\x03\xff\xfe\x00\x80", 8));

  const auto reqs = take_requests();
  REQUIRE(reqs.size() == 4);
  CHECK(reqs[0] == "host:transport:serial1");
  CHECK(reqs[1] == "shell:echo hi");
  CHECK(reqs[2] == "host:transport:serial1");
  CHECK(reqs[3] == "exec:screencap");
}

TEST_CASE("AdbClient FAIL payload becomes DeviceError and is transient-aware") {
  FakeAdbServer server([](SOCKET s, int) {
    record_request(s);
    send_all_sock(s, fail_reply("device offline"));
  });
  AdbClient client("127.0.0.1", server.port());
  bool threw = false;
  try {
    client.shell("serial1", "echo hi");
  } catch (const DeviceError& e) {
    threw = true;
    CHECK(std::string(e.what()) == "device offline");
    CHECK(is_transient_adb_error(e.what()));
  }
  CHECK(threw);
  take_requests();
}

TEST_CASE("AdbClient protocol fault on bad status") {
  FakeAdbServer server([](SOCKET s, int) {
    record_request(s);
    send_all_sock(s, "XXXX");
  });
  AdbClient client("127.0.0.1", server.port());
  CHECK_THROWS_WITH_AS(client.shell("serial1", "echo hi"), doctest::Contains("protocol fault"),
                       DeviceError);
  take_requests();
}

TEST_CASE("AdbClient connect/disconnect (already connected is success)") {
  take_requests();
  FakeAdbServer server([](SOCKET s, int index) {
    record_request(s);
    if (index == 0) {
      send_all_sock(s, fail_reply("already connected to 127.0.0.1:16384"));
    } else if (index == 1) {
      send_all_sock(s, ok_reply("connected to 127.0.0.1:16384"));
    } else {
      send_all_sock(s, ok_reply("disconnected 127.0.0.1:16384"));
    }
  });
  AdbClient client("127.0.0.1", server.port());
  CHECK(client.connect_device("127.0.0.1", 16384) == "already connected to 127.0.0.1:16384");
  CHECK(client.connect_device("127.0.0.1", 16384) == "connected to 127.0.0.1:16384");
  CHECK(client.disconnect_device("127.0.0.1", 16384) == "disconnected 127.0.0.1:16384");
  CHECK((take_requests() ==
         std::vector<std::string>{"host:connect:127.0.0.1:16384", "host:connect:127.0.0.1:16384",
                                  "host:disconnect:127.0.0.1:16384"}));
}

TEST_CASE("AdbClient timeout aborts request") {
  take_requests();
  FakeAdbServer server([](SOCKET s, int) {
    record_request(s);
    test_sleep_ms(600);
    send_all_sock(s, "OKAY");
    send_all_sock(s, "OKAY");
    send_all_sock(s, "late");
  });
  AdbClient client("127.0.0.1", server.port());
  const auto t0 = std::chrono::steady_clock::now();
  CHECK_THROWS_WITH_AS(client.shell("serial1", "sleep", 0.15), doctest::Contains("timed out"),
                       DeviceError);
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
          .count();
  CHECK(elapsed < 500);
  take_requests();
}

TEST_CASE("AdbClient stop flag cancels a pending command") {
  FakeAdbServer server([](SOCKET s, int) {
    record_request(s);
    test_sleep_ms(500);
  });
  AdbClient client("127.0.0.1", server.port());
  client.request_stop();
  const auto t0 = std::chrono::steady_clock::now();
  CHECK_THROWS_WITH_AS(client.shell("serial1", "echo hi", 2.0), doctest::Contains("cancelled"),
                       DeviceError);
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
          .count();
  CHECK(elapsed < 300);
  client.clear_stop();
  take_requests();
}

TEST_CASE("AdbClient connection errors mention cannot connect") {
  // Bind a socket to get a port, then close it so connect is refused.
  ensure_wsa();
  SOCKET tmp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  bind(tmp, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
  int len = sizeof(addr);
  getsockname(tmp, reinterpret_cast<sockaddr*>(&addr), &len);
  const int dead_port = ntohs(addr.sin_port);
  closesocket(tmp);
  AdbClient client("127.0.0.1", dead_port);
  CHECK_THROWS_WITH_AS(client.shell("serial1", "x", 1.0), doctest::Contains("cannot connect"),
                       DeviceError);
}

TEST_CASE("run_process captures stdout/stderr, exit code, timeout and quoting") {
  const std::filesystem::path cmd = L"C:\\Windows\\System32\\cmd.exe";
  const ProcessResult r1 = run_process(cmd, {"/c", "echo hello world"}, 10.0);
  CHECK_FALSE(r1.timed_out);
  CHECK(r1.exit_code == 0);
  CHECK(r1.stdout_data.find("hello world") != std::string::npos);

  const ProcessResult r2 = run_process(cmd, {"/c", "exit 3"}, 10.0);
  CHECK_FALSE(r2.timed_out);
  CHECK(r2.exit_code == 3);

  const ProcessResult r3 = run_process(cmd, {"/c", "echo oops 1>&2 & exit 1"}, 10.0);
  CHECK(r3.exit_code == 1);
  CHECK(r3.stderr_data.find("oops") != std::string::npos);

  const ProcessResult r4 =
      run_process(cmd, {"/c", "ping -n 5 127.0.0.1 > nul"}, 0.2);
  CHECK(r4.timed_out);

  // Unicode + spaces round-trip through UTF-8 -> UTF-16 command line quoting.
  const std::wstring line = build_command_line(L"prog.exe", {L"plain", L"two words", L"a\"b", L"end\\"});
  CHECK(line == L"prog.exe plain \"two words\" \"a\\\"b\" end\\");
  const std::wstring quoted_trailing =
      build_command_line(L"prog.exe", {L"dir with space\\"});
  CHECK(quoted_trailing == L"prog.exe \"dir with space\\\\\"");
}

namespace {

std::string fake_raw_screencap() {
  auto append_u32 = [](std::string& out, uint32_t v) {
    char buf[4];
    std::memcpy(buf, &v, 4);
    out.append(buf, 4);
  };
  std::string raw;
  append_u32(raw, 2);
  append_u32(raw, 2);
  append_u32(raw, 5);  // BGRA_8888
  append_u32(raw, 0);
  const unsigned char pixels[16] = {
      10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 100, 110, 120, 255};
  raw.append(reinterpret_cast<const char*>(pixels), sizeof(pixels));
  return raw;
}

int dead_local_port() {
  ensure_wsa();
  SOCKET tmp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  bind(tmp, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
  int len = sizeof(addr);
  getsockname(tmp, reinterpret_cast<sockaddr*>(&addr), &len);
  const int port = ntohs(addr.sin_port);
  closesocket(tmp);
  return port;
}

}  // namespace

TEST_CASE("MumuDevice socket/auto transport: shell, foreground_package, raw screenshot") {
  const std::string raw = fake_raw_screencap();
  FakeAdbServer server([&raw](SOCKET s, int) {
    std::string req;
    if (!read_request(s, &req)) return;
    send_all_sock(s, "OKAY");
    if (!read_request(s, &req)) return;
    if (req.rfind("shell:", 0) == 0) {
      send_all_sock(s, "OKAY");
      if (req.find("dumpsys window") != std::string::npos) {
        send_all_sock(s, "  mCurrentFocus=Window{abc u0 com.game.pkg/com.game.Main}\r\n");
      } else {
        send_all_sock(s, "hi\r\n");
      }
    } else if (req == "exec:screencap") {
      send_all_sock(s, "OKAY");
      send_all_sock(s, raw);
    } else {
      send_all_sock(s, fail_reply("unknown service"));
    }
  });

  for (const char* mode : {"socket", "auto"}) {
    CAPTURE(mode);
    Config cfg;
    cfg.adb_transport = mode;
    cfg.mumu_dir = R"(C:\nonexistent_mumu_for_socket_test)";
    MumuDevice dev(cfg, "serial1", "127.0.0.1", server.port());
    CHECK(dev.shell("echo hi") == "hi");
    CHECK(dev.foreground_package() == "com.game.pkg");
    const cv::Mat img = dev.screenshot();
    REQUIRE(img.rows == 2);
    REQUIRE(img.cols == 2);
    CHECK(img.at<cv::Vec3b>(0, 0) == cv::Vec3b(10, 20, 30));
    CHECK(img.at<cv::Vec3b>(1, 1) == cv::Vec3b(100, 110, 120));
  }
}

TEST_CASE("MumuDevice socket connect/reconnect and adb_devices via host protocol") {
  FakeAdbServer server([](SOCKET s, int) {
    std::string req;
    if (!read_request(s, &req)) return;
    if (req.rfind("host:connect:", 0) == 0) {
      send_all_sock(s, ok_reply("connected to 127.0.0.1:12345"));
    } else if (req.rfind("host:disconnect:", 0) == 0) {
      send_all_sock(s, ok_reply("disconnected 127.0.0.1:12345"));
    } else if (req == "host:devices") {
      send_all_sock(s, ok_reply("127.0.0.1:12345\tdevice\n"));
    } else {
      send_all_sock(s, fail_reply("unexpected host request"));
    }
  });
  Config cfg;
  cfg.adb_transport = "socket";
  cfg.adb_port = 12345;
  MumuDevice dev(cfg, std::nullopt, "127.0.0.1", server.port());
  CHECK(dev.connect(1.0) == "127.0.0.1:12345");
  REQUIRE(dev.serial().has_value());
  CHECK(*dev.serial() == "127.0.0.1:12345");
  CHECK(dev.reconnect(1.0));
  const auto devices = dev.adb_devices();
  REQUIRE(devices.size() == 1);
  CHECK(devices[0].first == "127.0.0.1:12345");
  CHECK(devices[0].second == "device");
}

TEST_CASE("MumuDevice auto transport falls back to adb.exe when socket unavailable") {
#ifdef HAIL_HYDRA_FAKE_ADB_PATH
  testutil::TempDir tmp;
  const std::filesystem::path exe_dir = tmp.path / "nx_main";
  std::filesystem::create_directories(exe_dir);
  std::filesystem::copy_file(std::filesystem::path(HAIL_HYDRA_FAKE_ADB_PATH),
                             exe_dir / "adb.exe");
  Config cfg;
  cfg.mumu_dir = path_to_utf8(tmp.path);
  cfg.adb_transport = "auto";
  const int dead_port = dead_local_port();
  MumuDevice dev(cfg, "serial1", "127.0.0.1", dead_port);
  CHECK(dev.shell("echo hi") == "hi");
  CHECK(dev.foreground_package() == "fake.game");
  const cv::Mat img = dev.screenshot();
  REQUIRE(img.rows == 2);
  REQUIRE(img.cols == 2);
  CHECK(img.at<cv::Vec3b>(0, 0) == cv::Vec3b(10, 20, 30));

  // Explicit legacy process mode still works.
  cfg.adb_transport = "process";
  MumuDevice legacy(cfg, "serial1", "127.0.0.1", dead_port);
  CHECK(legacy.shell("echo hi") == "hi");
  CHECK(legacy.foreground_package() == "fake.game");

  // Explicit socket mode does not silently fall back (non-transient FAIL).
  FakeAdbServer fail_server([](SOCKET s, int) {
    std::string req;
    if (!read_request(s, &req)) return;
    send_all_sock(s, "OKAY");
    if (!read_request(s, &req)) return;
    send_all_sock(s, fail_reply("unauthorized"));
  });
  Config sock_cfg = cfg;
  sock_cfg.adb_transport = "socket";
  MumuDevice sock(sock_cfg, "serial1", "127.0.0.1", fail_server.port());
  CHECK_THROWS_WITH_AS(sock.shell("echo hi"), doctest::Contains("unauthorized"), DeviceError);
#else
  MESSAGE("fake_adb path not defined; skipping");
#endif
}
