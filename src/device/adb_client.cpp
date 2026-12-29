#include "device/adb_client.h"

#include "core/utf8.h"
#include "device/device_error.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>

namespace hail_hydra {

namespace {

void ensure_winsock() {
  static std::once_flag once;
  std::call_once(once, [] {
    WSADATA data{};
    WSAStartup(MAKEWORD(2, 2), &data);
  });
}

double mono_sec() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return duration_cast<microseconds>(steady_clock::now() - start).count() / 1e6;
}

std::string winsock_error_text(int code) {
  switch (code) {
    case WSAECONNRESET:
      return "connection reset by peer";
    case WSAECONNREFUSED:
      return "connection refused";
    case WSAETIMEDOUT:
      return "connection timed out";
    case WSAECONNABORTED:
      return "connection aborted (broken pipe)";
    case WSAENETUNREACH:
      return "network unreachable";
    default:
      return "winsock error " + std::to_string(code);
  }
}

void set_blocking(SOCKET s, bool blocking) {
  u_long mode = blocking ? 0 : 1;
  ioctlsocket(s, FIONBIO, &mode);
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

size_t parse_hex4(const std::string& s) {
  if (s.size() < 4) throw DeviceError("protocol fault: short hex length");
  size_t value = 0;
  for (int i = 0; i < 4; ++i) {
    const int digit = hex_value(s[i]);
    if (digit < 0) throw DeviceError("protocol fault: invalid hex length");
    value = (value << 4) | static_cast<size_t>(digit);
  }
  return value;
}

}  // namespace

struct AdbClient::Socket {
  SOCKET s = INVALID_SOCKET;
  std::string buf;  // read-ahead buffer (recv may deliver status+payload together)
  Socket() = default;
  explicit Socket(SOCKET sock) : s(sock) {}
  ~Socket() {
    if (s != INVALID_SOCKET) closesocket(s);
  }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
};

AdbClient::AdbClient(std::string host, int port) : host_(std::move(host)), port_(port) {
  if (port_ <= 0) {
    int env_port = 0;
    char* env_value = nullptr;
    size_t env_len = 0;
    if (_dupenv_s(&env_value, &env_len, "ANDROID_ADB_SERVER_PORT") == 0 && env_value != nullptr) {
      env_port = std::atoi(env_value);
      std::free(env_value);
    }
    port_ = env_port > 0 ? env_port : 5037;
  }
  ensure_winsock();
}

AdbClient::Socket AdbClient::open_connection(double timeout_sec) {
  const double deadline = mono_sec() + timeout_sec;
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;
  const std::string port_text = std::to_string(port_);
  addrinfo* results = nullptr;
  const int rc = getaddrinfo(host_.c_str(), port_text.c_str(), &hints, &results);
  if (rc != 0 || results == nullptr) {
    if (results) freeaddrinfo(results);
    throw DeviceError("cannot connect to adb server " + host_ + ":" + port_text);
  }

  int last_error = 0;
  for (addrinfo* ai = results; ai != nullptr; ai = ai->ai_next) {
    SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s == INVALID_SOCKET) {
      last_error = WSAGetLastError();
      continue;
    }
    set_blocking(s, false);
    int cr = connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
    if (cr == SOCKET_ERROR) {
      last_error = WSAGetLastError();
      if (last_error != WSAEWOULDBLOCK && last_error != WSAEINPROGRESS) {
        closesocket(s);
        continue;
      }
      bool connected = false;
      while (true) {
        if (stop_.load()) {
          closesocket(s);
          freeaddrinfo(results);
          throw DeviceError("adb request cancelled");
        }
        const double remaining = deadline - mono_sec();
        if (remaining <= 0.0) break;
        const DWORD slice_ms = static_cast<DWORD>(std::min(remaining * 1000.0, 100.0));
        fd_set write_set;
        FD_ZERO(&write_set);
        FD_SET(s, &write_set);
        fd_set except_set;
        FD_ZERO(&except_set);
        FD_SET(s, &except_set);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = static_cast<long>(slice_ms * 1000);
        const int sel = select(0, nullptr, &write_set, &except_set, &tv);
        if (sel < 0) {
          last_error = WSAGetLastError();
          break;
        }
        if (sel > 0) {
          int so_error = 0;
          int len = sizeof(so_error);
          getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_error), &len);
          if (FD_ISSET(s, &write_set) && so_error == 0) {
            connected = true;
          } else {
            last_error = so_error != 0 ? so_error : WSAECONNREFUSED;
          }
          break;
        }
      }
      if (!connected) {
        closesocket(s);
        continue;
      }
    }
    int flag = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&flag), sizeof(flag));
    freeaddrinfo(results);
    return Socket(s);
  }
  freeaddrinfo(results);
  const std::string reason = last_error != 0 ? winsock_error_text(last_error) : "timed out";
  throw DeviceError("cannot connect to adb server " + host_ + ":" + port_text + " (" + reason + ")");
}

void AdbClient::wait_io(Socket& sock, bool want_read, double deadline_sec) {
  while (true) {
    if (stop_.load()) throw DeviceError("adb request cancelled");
    const double remaining = deadline_sec - mono_sec();
    if (remaining <= 0.0) throw DeviceError("adb command timed out");
    const DWORD slice_ms = static_cast<DWORD>(std::min(remaining * 1000.0, 100.0));
    fd_set read_set;
    fd_set write_set;
    fd_set except_set;
    FD_ZERO(&read_set);
    FD_ZERO(&write_set);
    FD_ZERO(&except_set);
    FD_SET(sock.s, want_read ? &read_set : &write_set);
    FD_SET(sock.s, &except_set);
    timeval tv{};
    tv.tv_sec = 0;
    tv.tv_usec = static_cast<long>(slice_ms * 1000);
    const int sel = select(0, want_read ? &read_set : nullptr, want_read ? nullptr : &write_set,
                           &except_set, &tv);
    if (sel < 0) {
      const int err = WSAGetLastError();
      if (err == WSAEINTR) continue;
      throw DeviceError(winsock_error_text(err));
    }
    if (sel == 0) continue;
    if (FD_ISSET(sock.s, &except_set)) {
      throw DeviceError("connection reset by peer (adb server)");
    }
    if (FD_ISSET(sock.s, want_read ? &read_set : &write_set)) return;
  }
}

void AdbClient::send_all(Socket& sock, const std::string& data, double deadline_sec) {
  size_t sent = 0;
  while (sent < data.size()) {
    const int n = send(sock.s, data.data() + sent, static_cast<int>(data.size() - sent), 0);
    if (n == SOCKET_ERROR) {
      const int err = WSAGetLastError();
      if (err == WSAEWOULDBLOCK) {
        wait_io(sock, false, deadline_sec);
        continue;
      }
      throw DeviceError(winsock_error_text(err));
    }
    if (n == 0) throw DeviceError("error: closed while sending to adb server");
    sent += static_cast<size_t>(n);
  }
}

bool AdbClient::read_more(Socket& sock, double deadline_sec) {
  char buf[65536];
  for (;;) {
    wait_io(sock, true, deadline_sec);
    const int n = recv(sock.s, buf, sizeof(buf), 0);
    if (n > 0) {
      sock.buf.append(buf, static_cast<size_t>(n));
      return true;
    }
    if (n == 0) return false;  // EOF
    const int err = WSAGetLastError();
    if (err == WSAEWOULDBLOCK) continue;
    throw DeviceError(winsock_error_text(err));
  }
}

std::string AdbClient::read_exact(Socket& sock, size_t n, double deadline_sec) {
  while (sock.buf.size() < n) {
    if (!read_more(sock, deadline_sec)) {
      throw DeviceError("error: closed (adb server closed connection)");
    }
  }
  std::string out = sock.buf.substr(0, n);
  sock.buf.erase(0, n);
  return out;
}

std::string AdbClient::read_to_eof(Socket& sock, double deadline_sec) {
  std::string out;
  out.swap(sock.buf);
  while (read_more(sock, deadline_sec)) {
    out += sock.buf;
    sock.buf.clear();
  }
  return out;
}

void AdbClient::send_request(Socket& sock, const std::string& request, double deadline_sec) {
  if (request.size() > 0xffff) throw DeviceError("adb request too long");
  char header[8];
  std::snprintf(header, sizeof(header), "%04x", static_cast<unsigned>(request.size()));
  std::string payload(header, 4);
  payload += request;
  send_all(sock, payload, deadline_sec);
}

void AdbClient::read_status(Socket& sock, double deadline_sec) {
  const std::string status = read_exact(sock, 4, deadline_sec);
  if (status == "OKAY") return;
  if (status == "FAIL") {
    const std::string length_text = read_exact(sock, 4, deadline_sec);
    const size_t len = parse_hex4(length_text);
    const std::string msg = len > 0 ? read_exact(sock, len, deadline_sec) : std::string();
    throw DeviceError(msg.empty() ? "adb FAIL" : msg);
  }
  throw DeviceError("protocol fault: unexpected status " + status);
}

std::string AdbClient::read_payload(Socket& sock, double deadline_sec) {
  const std::string length_text = read_exact(sock, 4, deadline_sec);
  const size_t len = parse_hex4(length_text);
  return len > 0 ? read_exact(sock, len, deadline_sec) : std::string();
}

std::string AdbClient::host_query(const std::string& request, double timeout_sec) {
  const double deadline = mono_sec() + timeout_sec;
  Socket sock = open_connection(timeout_sec);
  send_request(sock, request, deadline);
  read_status(sock, deadline);
  return read_payload(sock, deadline);
}

std::vector<std::pair<std::string, std::string>> AdbClient::devices(double timeout_sec) {
  const std::string payload = host_query("host:devices", timeout_sec);
  std::vector<std::pair<std::string, std::string>> out;
  std::istringstream iss(payload);
  std::string line;
  while (std::getline(iss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::istringstream parts(line);
    std::string serial;
    std::string state;
    if (parts >> serial >> state) out.emplace_back(serial, state);
  }
  return out;
}

std::string AdbClient::connect_device(const std::string& host, int port, double timeout_sec) {
  try {
    return host_query("host:connect:" + host + ":" + std::to_string(port), timeout_sec);
  } catch (const DeviceError& e) {
    // "already connected to ..." is success for adb connect.
    if (std::string(e.what()).find("already connected") != std::string::npos) return e.what();
    throw;
  }
}

std::string AdbClient::disconnect_device(const std::string& host, int port, double timeout_sec) {
  return host_query("host:disconnect:" + host + ":" + std::to_string(port), timeout_sec);
}

void AdbClient::transport(Socket& sock, const std::string& serial, double deadline_sec) {
  send_request(sock, "host:transport:" + serial, deadline_sec);
  read_status(sock, deadline_sec);
}

std::string AdbClient::shell(const std::string& serial, const std::string& command,
                             double timeout_sec) {
  const double deadline = mono_sec() + timeout_sec;
  Socket sock = open_connection(timeout_sec);
  transport(sock, serial, deadline);
  send_request(sock, "shell:" + command, deadline);
  read_status(sock, deadline);
  const std::string raw = read_to_eof(sock, deadline);
  return utf8_lossy(raw);
}

std::string AdbClient::exec_screencap(const std::string& serial, double timeout_sec) {
  const double deadline = mono_sec() + timeout_sec;
  Socket sock = open_connection(timeout_sec);
  transport(sock, serial, deadline);
  send_request(sock, "exec:screencap", deadline);
  read_status(sock, deadline);
  // Avoid repeated 5.76 MB buffer reallocations per captured frame.
  sock.buf.reserve(8u * 1024u * 1024u);
  return read_to_eof(sock, deadline);
}

}  // namespace hail_hydra
