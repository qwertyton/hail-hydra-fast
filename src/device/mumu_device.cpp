#include "device/mumu_device.h"

#include "core/imgio.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "device/win_process.h"

#include <windows.h>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <regex>
#include <sstream>

namespace hail_hydra {

namespace {

std::string strip_ws(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  auto is_ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; };
  while (b < e && is_ws(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && is_ws(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

std::string lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::vector<std::string> split_lines(const std::string& text) {
  std::vector<std::string> lines;
  std::string cur;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '\r') {
      lines.push_back(cur);
      cur.clear();
      if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
    } else if (c == '\n') {
      lines.push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  if (!cur.empty()) lines.push_back(cur);
  return lines;
}

std::string join_args(const std::vector<std::string>& args, size_t start = 0) {
  std::string out;
  for (size_t i = start; i < args.size(); ++i) {
    if (i > start) out.push_back(' ');
    out += args[i];
  }
  return out;
}

std::string format_num(double v) {
  char buf[64];
  if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) {
    std::snprintf(buf, sizeof(buf), "%.0f", v);
  } else {
    std::snprintf(buf, sizeof(buf), "%g", v);
  }
  return buf;
}

bool json_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

std::string py_repr(const std::string& s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\\') out += "\\\\";
    else if (c == '\'') out += "\\'";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else out.push_back(c);
  }
  out.push_back('\'');
  return out;
}

}  // namespace

MumuDevice::MumuDevice(Config cfg, std::optional<std::string> serial, std::string adb_host,
                       int adb_server_port)
    : cfg_(std::move(cfg)),
      serial_(std::move(serial)),
      socket_client_(std::move(adb_host), adb_server_port) {}

std::string MumuDevice::run_command(const std::filesystem::path& exe,
                                    const std::vector<std::string>& args, double timeout_sec,
                                    bool binary) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(exe, ec)) {
    throw DeviceError("ไม่พบไฟล์: " + path_to_utf8(exe));
  }
  ProcessResult result;
  try {
    result = run_process(exe, args, timeout_sec, binary ? (8u * 1024u * 1024u) : 0);
  } catch (const std::exception& e) {
    throw DeviceError(e.what());
  }
  if (result.timed_out) {
    throw DeviceError("คำสั่งใช้เวลานานเกิน " + format_num(timeout_sec) + "s: " +
                      path_to_utf8(exe.filename()) + (args.empty() ? "" : " " + join_args(args)));
  }
  if (result.exit_code != 0) {
    std::string raw_err = !result.stderr_data.empty() ? result.stderr_data : result.stdout_data;
    const std::string err = strip_ws(utf8_lossy(raw_err));
    throw DeviceError(path_to_utf8(exe.filename()) + (args.empty() ? "" : " " + join_args(args)) +
                      " ล้มเหลว: " + err);
  }
  (void)binary;
  return result.stdout_data;
}

std::string MumuDevice::run_text(const std::filesystem::path& exe,
                                 const std::vector<std::string>& args, double timeout_sec) {
  const std::string raw = run_command(exe, args, timeout_sec, false);
  return strip_ws(utf8_lossy(raw));
}

std::string MumuDevice::manager(const std::vector<std::string>& args, double timeout_sec) {
  return run_text(cfg_.manager_path(), args, timeout_sec);
}

bool MumuDevice::try_socket_command(const std::vector<std::string>& args, double timeout_sec,
                                    std::string* out) {
  if (args.empty()) return false;
  if (args[0] == "shell" && args.size() >= 2) {
    *out = socket_client_.shell(*serial_, join_args(args, 1), timeout_sec);
    return true;
  }
  if (args[0] == "exec-out" && args.size() == 2 && args[1] == "screencap") {
    *out = socket_client_.exec_screencap(*serial_, timeout_sec);
    return true;
  }
  return false;
}

std::string MumuDevice::adb_once(const std::vector<std::string>& args, double timeout_sec,
                                 bool binary) {
  const std::string mode = lower_ascii(cfg_.adb_transport);
  const bool auto_mode = mode == "auto";
  const bool wants_socket = (mode == "socket" || auto_mode) && !socket_unavailable_;
  // Probe support without connecting for commands that are process-only
  // (e.g. pull, exec-out screencap -p).
  const bool supported = (!args.empty() && args[0] == "shell" && args.size() >= 2) ||
                         (args.size() == 2 && args[0] == "exec-out" && args[1] == "screencap");
  if (wants_socket && supported) {
    std::string error_text;
    for (int socket_try = 0; socket_try < 2; ++socket_try) {
      try {
        std::string out;
        if (try_socket_command(args, timeout_sec, &out)) return out;
        break;  // command not supported by socket path -> process fallback
      } catch (const DeviceError& e) {
        error_text = e.what();
        const bool server_down = error_text.find("cannot connect to adb server") != std::string::npos;
        if (server_down && !tried_start_server_) {
          // Try to start the ADB server once through adb.exe, then retry socket.
          tried_start_server_ = true;
          try {
            run_process(cfg_.adb_path(), {"start-server"}, 30.0);
          } catch (...) {
          }
          continue;
        }
        break;
      }
    }
    if (error_text.empty()) {
      // Socket path returned without data/error (should not happen) -> process.
    } else if (auto_mode) {
      if (error_text.find("cannot connect to adb server") != std::string::npos) {
        socket_unavailable_ = true;
      }
      // Per-command fallback to adb.exe for device/protocol errors.
    } else {
      throw DeviceError(error_text);
    }
  }
  std::vector<std::string> full = {"-s", *serial_};
  full.insert(full.end(), args.begin(), args.end());
  return run_command(cfg_.adb_path(), full, timeout_sec, binary);
}

std::string MumuDevice::adb(const std::vector<std::string>& args, double timeout_sec, bool binary) {
  std::string last_err;
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (!serial_) connect();
    try {
      return adb_once(args, timeout_sec, binary);
    } catch (const DeviceError& e) {
      last_err = e.what();
      if (attempt >= 2 || !is_transient_adb_error(last_err)) throw;
      sleep_seconds(0.6 * (attempt + 1));
      reconnect(5.0);
    }
  }
  throw DeviceError(last_err);
}

Json MumuDevice::instance_info() {
  const std::string out = manager({"info", "-v", std::to_string(cfg_.instance)});
  const size_t start = out.find('{');
  const size_t end = out.rfind('}');
  if (start == std::string::npos || end == std::string::npos) {
    throw DeviceError("อ่านข้อมูลจาก MuMuManager ไม่ได้: " + py_repr(out));
  }
  auto parsed = try_parse_json(out.substr(start, end - start + 1));
  if (!parsed) throw DeviceError("แปลง JSON จาก MuMuManager ไม่ได้: " + py_repr(out));
  return *parsed;
}

std::vector<Json> MumuDevice::all_instances() {
  const std::string out = manager({"info", "-v", "all"});
  const size_t start = out.find('{');
  const size_t end = out.rfind('}');
  if (start == std::string::npos || end == std::string::npos) {
    throw DeviceError("อ่านข้อมูลจาก MuMuManager ไม่ได้: " + py_repr(out));
  }
  auto parsed = try_parse_json(out.substr(start, end - start + 1));
  if (!parsed || !parsed->is_object()) {
    throw DeviceError("แปลง JSON จาก MuMuManager ไม่ได้: " + py_repr(out));
  }
  std::vector<Json> rows;
  for (auto it = parsed->begin(); it != parsed->end(); ++it) {
    rows.push_back(it.value());
  }
  auto index_of = [](const Json& row) {
    if (!row.is_object()) return 0;
    auto it = row.find("index");
    if (it == row.end() || !it->is_number()) return 0;
    return static_cast<int>(it->get<double>());
  };
  std::stable_sort(rows.begin(), rows.end(),
                   [&](const Json& a, const Json& b) { return index_of(a) < index_of(b); });
  return rows;
}

void MumuDevice::launch(bool wait, double timeout_sec) {
  const Json info = instance_info();
  auto flag = [&](const char* key) {
    auto it = info.find(key);
    return it != info.end() && json_truthy(*it);
  };
  if (!flag("is_process_started") && !flag("is_android_started")) {
    manager({"api", "-v", std::to_string(cfg_.instance), "launch_player"}, 60.0);
  }
  if (!wait) return;
  const double deadline = now_sec() + std::max(0.0, timeout_sec);
  for (;;) {
    try {
      const Json cur = instance_info();
      auto it = cur.find("is_process_started");
      if (it != cur.end() && json_truthy(*it)) {
        const double remaining = std::max(1.0, deadline - now_sec());
        connect(remaining);
        return;
      }
    } catch (const DeviceError&) {
    }
    if (now_sec() >= deadline) {
      throw DeviceError("MuMu instance " + std::to_string(cfg_.instance) +
                        " ไม่ยอมเริ่มทำงานภายใน " + format_num(timeout_sec) + " วิ");
    }
    sleep_seconds(1.5);
  }
}

void MumuDevice::shutdown() {
  manager({"api", "-v", std::to_string(cfg_.instance), "shutdown_player"}, 60.0);
}

int MumuDevice::port() {
  if (cfg_.adb_port) return *cfg_.adb_port;
  const Json info = instance_info();
  auto started = info.find("is_process_started");
  if (started != info.end() && !json_truthy(*started)) {
    throw DeviceError("MuMu instance " + std::to_string(cfg_.instance) +
                      " ยังไม่เปิดอยู่ — เปิดก่อนด้วยคำสั่ง:\n"
                      "  python bot.py launch\n  หรือ \"" +
                      path_to_utf8(cfg_.manager_path()) + "\" api -v " +
                      std::to_string(cfg_.instance) + " launch_player");
  }
  auto it = info.find("adb_port");
  if (it == info.end() || it->is_null() || (it->is_number() && it->get<double>() == 0.0) ||
      (it->is_string() && it->get<std::string>().empty())) {
    throw DeviceError("ยังไม่พบ adb_port ของ MuMu — รอให้ emulator บูตเสร็จแล้วลองใหม่");
  }
  if (it->is_number()) return static_cast<int>(it->get<double>());
  if (it->is_string()) return std::stoi(it->get<std::string>());
  throw DeviceError("ยังไม่พบ adb_port ของ MuMu — รอให้ emulator บูตเสร็จแล้วลองใหม่");
}

std::vector<std::pair<std::string, std::string>> MumuDevice::adb_devices() {
  const std::string mode = lower_ascii(cfg_.adb_transport);
  if ((mode == "socket" || mode == "auto") && !socket_unavailable_) {
    try {
      return socket_client_.devices(30.0);
    } catch (const DeviceError& e) {
      if (mode == "socket") throw;
      if (std::string(e.what()).find("cannot connect to adb server") != std::string::npos) {
        socket_unavailable_ = true;
      }
      // "auto": fall back to adb.exe below.
    }
  }
  const std::string out = run_text(cfg_.adb_path(), {"devices"}, 30.0);
  std::vector<std::pair<std::string, std::string>> result;
  const auto lines = split_lines(out);
  for (size_t i = 1; i < lines.size(); ++i) {
    std::istringstream parts(lines[i]);
    std::string name;
    std::string state;
    if (parts >> name >> state) result.emplace_back(name, state);
  }
  return result;
}

std::string MumuDevice::connect(double wait_sec) {
  const double deadline = now_sec() + std::max(0.0, wait_sec);
  std::string addr;
  std::string last_err;
  const std::string mode = lower_ascii(cfg_.adb_transport);
  const bool use_socket = (mode == "socket" || mode == "auto") && !socket_unavailable_;
  for (;;) {
    try {
      const int p = port();
      addr = "127.0.0.1:" + std::to_string(p);
      std::string out;
      if (use_socket) {
        try {
          out = socket_client_.connect_device("127.0.0.1", p, 15.0);
        } catch (const DeviceError& e) {
          if (mode == "socket") throw;
          if (std::string(e.what()).find("cannot connect to adb server") != std::string::npos) {
            socket_unavailable_ = true;
          }
          out = run_text(cfg_.adb_path(), {"connect", addr}, 15.0);
        }
      } else {
        out = run_text(cfg_.adb_path(), {"connect", addr}, 15.0);
      }
      if (lower_ascii(out).find("connected") != std::string::npos) serial_ = addr;
      const auto devices = adb_devices();
      std::string state;
      for (const auto& [name, st] : devices) {
        if (name == addr) {
          state = st;
          break;
        }
      }
      if (state == "device") {
        serial_ = addr;
        return addr;
      }
      if (state == "offline") {
        try {
          if ((mode == "socket" || mode == "auto") && !socket_unavailable_) {
            try {
              socket_client_.disconnect_device("127.0.0.1", p, 10.0);
            } catch (const DeviceError&) {
              if (mode == "socket") throw;
              run_text(cfg_.adb_path(), {"disconnect", addr}, 10.0);
            }
          } else {
            run_text(cfg_.adb_path(), {"disconnect", addr}, 10.0);
          }
        } catch (const DeviceError&) {
        }
        serial_.reset();
        last_err = addr + " offline";
      } else {
        for (const auto& [name, st] : devices) {
          if (name.rfind("emulator-", 0) == 0 && st == "device") {
            serial_ = name;
            return name;
          }
        }
        last_err = out;
      }
    } catch (const DeviceError& e) {
      last_err = e.what();
    }
    if (now_sec() >= deadline) {
      const std::string target = addr.empty() ? ("instance " + std::to_string(cfg_.instance)) : addr;
      throw DeviceError("เชื่อม ADB " + target + " ไม่สำเร็จภายใน " + format_num(wait_sec) +
                        " วิ — ตรวจว่า MuMu บูตเสร็จและเปิด ADB อยู่ (" + last_err + ")");
    }
    sleep_seconds(1.5);
  }
}

bool MumuDevice::reconnect(double wait_sec) {
  serial_.reset();
  // Allow the socket path to be retried after a reconnect (server may be back).
  socket_unavailable_ = false;
  tried_start_server_ = false;
  try {
    connect(wait_sec);
    return true;
  } catch (const DeviceError&) {
    return false;
  }
}

std::string MumuDevice::ensure() {
  if (!serial_) connect();
  return *serial_;
}

std::string MumuDevice::shell(const std::string& command, double timeout_sec) {
  const std::string raw = adb({"shell", command}, timeout_sec);
  return strip_ws(utf8_lossy(raw));
}

void MumuDevice::tap(int x, int y) {
  shell("input tap " + std::to_string(x) + " " + std::to_string(y));
}

void MumuDevice::swipe(int x1, int y1, int x2, int y2, int duration_ms) {
  shell("input swipe " + std::to_string(x1) + " " + std::to_string(y1) + " " +
        std::to_string(x2) + " " + std::to_string(y2) + " " + std::to_string(duration_ms));
}

void MumuDevice::long_press(int x, int y, int duration_ms) {
  shell("input swipe " + std::to_string(x) + " " + std::to_string(y) + " " +
        std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(duration_ms));
}

void MumuDevice::key(const std::string& key_name) {
  std::string key = strip_ws(key_name);
  std::string upper = key;
  for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const std::string code = upper.rfind("KEYCODE_", 0) == 0 ? upper : "KEYCODE_" + upper;
  shell("input keyevent " + code);
}

void MumuDevice::input_text(const std::string& text) {
  std::string payload;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (c == ' ') {
      payload += "%s";
    } else if (c == '\'') {
      payload += "'\\''";
    } else {
      payload.push_back(c);
    }
  }
  shell("input text '" + payload + "'");
}

void MumuDevice::clear_text() { shell("input keycombination 113 29; input keyevent 67"); }

std::optional<std::string> MumuDevice::resolve_launcher_activity(const std::string& package) {
  const std::vector<std::string> commands = {
      "cmd package resolve-activity --brief -a android.intent.action.MAIN "
      "-c android.intent.category.LAUNCHER " +
          package,
      "pm resolve-activity --brief -a android.intent.action.MAIN "
      "-c android.intent.category.LAUNCHER " +
          package,
  };
  for (const auto& cmd : commands) {
    std::string out;
    try {
      out = shell(cmd);
    } catch (const DeviceError&) {
      continue;
    }
    auto lines = split_lines(out);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
      const std::string line = strip_ws(*it);
      if (line.rfind(package + "/", 0) == 0 && line.find(' ') == std::string::npos) {
        return line;
      }
    }
  }
  return std::nullopt;
}

void MumuDevice::start_app(const std::string& package) {
  const std::string pkg = package.empty() ? cfg_.package : package;
  std::vector<std::string> errors;
  if (auto comp = resolve_launcher_activity(pkg)) {
    try {
      const std::string out = shell("am start -n " + *comp);
      const std::string low = lower_ascii(out);
      if (low.find("error:") == std::string::npos && low.find("exception") == std::string::npos &&
          low.find("unable to resolve") == std::string::npos) {
        return;
      }
      errors.push_back(out);
    } catch (const DeviceError& e) {
      errors.push_back(e.what());
    }
  }
  try {
    const std::string out = shell("monkey -p " + pkg + " -c android.intent.category.LAUNCHER 1");
    const std::string low = lower_ascii(out);
    if (low.find("no activities found") == std::string::npos &&
        low.find("monkey aborted") == std::string::npos) {
      return;
    }
    errors.push_back(out);
  } catch (const DeviceError& e) {
    errors.push_back(e.what());
  }
  std::string detail;
  if (!errors.empty()) {
    detail = strip_ws(errors.back());
    std::string flat;
    for (char c : detail) flat.push_back((c == '\n' || c == '\r') ? ' ' : c);
    detail = flat;
    // Python collapses with " / " for newlines; single line here is fine.
    if (detail.size() > 500) detail.resize(500);
  }
  throw DeviceError("เปิดแอป " + pkg + " ไม่ได้ — ตรวจว่าติดตั้งเกมใน MuMu instance นี้แล้วหรือยัง" +
                    (detail.empty() ? "" : " (" + detail + ")"));
}

std::vector<std::string> MumuDevice::list_packages(bool third_party) {
  const std::string out =
      shell(third_party ? "pm list packages -3" : "pm list packages");
  std::vector<std::string> pkgs;
  for (const auto& raw : split_lines(out)) {
    const std::string line = strip_ws(raw);
    if (line.rfind("package:", 0) == 0) pkgs.push_back(line.substr(8));
  }
  std::sort(pkgs.begin(), pkgs.end());
  return pkgs;
}

std::string MumuDevice::current_focus() {
  try {
    return shell("dumpsys window | grep -E 'mCurrentFocus|mFocusedApp' | head -n 4");
  } catch (const DeviceError&) {
    return "";
  }
}

std::string MumuDevice::foreground_package() {
  static const std::regex pat(R"((?:mCurrentFocus|mFocusedApp)=.*?\s([A-Za-z0-9_.]+)/)");
  std::string out;
  try {
    out = shell("dumpsys window | grep -E 'mCurrentFocus|mFocusedApp' | head -n 4");
  } catch (const DeviceError&) {
    out.clear();
  }
  std::smatch m;
  for (const auto& line : split_lines(out)) {
    if (line.find("mCurrentFocus") != std::string::npos && std::regex_search(line, m, pat)) {
      return m[1].str();
    }
  }
  if (std::regex_search(out, m, pat)) return m[1].str();
  std::string act;
  try {
    act = shell("dumpsys activity activities | grep -E 'mResumedActivity|topResumedActivity' | head -n 4");
  } catch (const DeviceError&) {
    return "";
  }
  static const std::regex pat2(R"(\s([A-Za-z0-9_.]+)/[A-Za-z0-9_.$]+)");
  if (std::regex_search(act, m, pat2)) return m[1].str();
  return "";
}

std::pair<int, int> MumuDevice::wm_size() {
  const std::string out = shell("wm size");
  int width = 0;
  int height = 0;
  for (const auto& raw : split_lines(out)) {
    if (raw.find("size:") == std::string::npos) continue;
    const size_t pos = raw.find("size:") + 5;
    std::string wh = strip_ws(raw.substr(pos));
    const std::string low = lower_ascii(wh);
    const size_t x = low.find('x');
    if (x == std::string::npos) continue;
    try {
      width = std::stoi(low.substr(0, x));
      height = std::stoi(low.substr(x + 1));
    } catch (...) {
    }
  }
  if (width == 0 || height == 0) {
    throw DeviceError("อ่านขนาดจอจาก wm size ไม่ได้: " + py_repr(out));
  }
  return {width, height};
}

std::pair<int, int> MumuDevice::display_size() {
  try {
    const std::string out = shell("dumpsys window displays | grep -m1 'cur='");
    static const std::regex pat(R"(cur=(\d+)x(\d+))");
    std::smatch m;
    if (std::regex_search(out, m, pat)) {
      return {std::stoi(m[1].str()), std::stoi(m[2].str())};
    }
  } catch (const DeviceError&) {
  }
  return wm_size();
}

cv::Mat MumuDevice::screenshot() {
  try {
    const std::string raw = adb({"exec-out", "screencap"}, 25.0, true);
    if (raw.size() >= 16) {
      uint32_t w = 0, h = 0, fmt = 0, colorspace = 0;
      std::memcpy(&w, raw.data() + 0, 4);
      std::memcpy(&h, raw.data() + 4, 4);
      std::memcpy(&fmt, raw.data() + 8, 4);
      std::memcpy(&colorspace, raw.data() + 12, 4);
      (void)colorspace;
      if (w > 0 && w <= 4000 && h > 0 && h <= 4000 && (fmt == 1 || fmt == 2 || fmt == 5)) {
        const size_t need = 16 + static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
        if (raw.size() >= need) {
          cv::Mat arr(static_cast<int>(h), static_cast<int>(w), CV_8UC4,
                      const_cast<char*>(raw.data() + 16));
          cv::Mat bgr;
          if (fmt == 5) {
            cv::cvtColor(arr, bgr, cv::COLOR_BGRA2BGR);
          } else {
            cv::cvtColor(arr, bgr, cv::COLOR_RGBA2BGR);
          }
          return bgr;
        }
      }
    }
  } catch (...) {
    // fall through to PNG
  }

  const std::string png = adb({"exec-out", "screencap", "-p"}, 25.0, true);
  if (auto img = imdecode_bytes(png, cv::IMREAD_COLOR)) return *img;

  const std::string remote = "/sdcard/_bot_shot.png";
  adb({"shell", "screencap -p " + remote}, 25.0);
  const std::filesystem::path local =
      std::filesystem::temp_directory_path() /
      ("hail_hydra_shot_" + std::to_string(GetCurrentProcessId()) + "_" +
       std::to_string(steady_ms()) + ".png");
  try {
    adb({"pull", remote, path_to_utf8(local)}, 25.0);
    auto img = imread_unicode(local, cv::IMREAD_COLOR);
    std::error_code ec;
    std::filesystem::remove(local, ec);
    if (img) return *img;
  } catch (...) {
    std::error_code ec;
    std::filesystem::remove(local, ec);
    throw;
  }
  throw DeviceError("แคปหน้าจอไม่สำเร็จ (decode PNG ไม่ได้)");
}

}  // namespace hail_hydra
