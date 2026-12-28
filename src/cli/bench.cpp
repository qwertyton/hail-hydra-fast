// Dev-only microbenchmarks for Phase 6 (SPEC.md section 7.1).
//
// Categories:
//   * ADB transport: shell / foreground / raw screencap via socket vs spawn
//     adb.exe (plus host:devices proxy when no device is connected).
//   * Vision: per-template matchTemplate (rgb / gray / white_text / masked)
//     single vs batch serial vs batch parallel + frame cache repeat hit.
//   * OCR: WinRT vs PowerShell on the login_state fixture.
//
// The transport benchmark never sends input events (no tap/swipe/key/start):
// `shell echo hi` is used as a command-latency proxy so a live game is not
// disturbed (documented in docs/phase6.md).

#include "cli/bench.h"

#include "core/config.h"
#include "core/imgio.h"
#include "core/json_util.h"
#include "core/paths.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "device/adb_client.h"
#include "device/mumu_device.h"
#include "device/win_process.h"
#include "ocr/ocr.h"
#include "vision/vision.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace hail_hydra {
namespace {

using Clock = std::chrono::steady_clock;

double ms_between(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

struct TimingStats {
  int n = 0;
  double median_ms = 0.0;
  double p95_ms = 0.0;
  double mean_ms = 0.0;
  double min_ms = 0.0;
  double max_ms = 0.0;
};

TimingStats summarize(std::vector<double> values) {
  TimingStats s;
  if (values.empty()) return s;
  std::sort(values.begin(), values.end());
  s.n = static_cast<int>(values.size());
  s.min_ms = values.front();
  s.max_ms = values.back();
  double sum = 0.0;
  for (double v : values) sum += v;
  s.mean_ms = sum / values.size();
  if (values.size() % 2 == 0) {
    s.median_ms = (values[values.size() / 2 - 1] + values[values.size() / 2]) / 2.0;
  } else {
    s.median_ms = values[values.size() / 2];
  }
  const size_t idx = static_cast<size_t>(std::ceil(0.95 * static_cast<double>(values.size()))) - 1;
  s.p95_ms = values[std::min(idx, values.size() - 1)];
  return s;
}

Json stats_json(const TimingStats& s, int decimals = 3) {
  Json j = Json::object();
  j["n"] = s.n;
  j["median_ms"] = std::round(s.median_ms * 1000.0) / 1000.0;
  j["p95_ms"] = std::round(s.p95_ms * 1000.0) / 1000.0;
  j["mean_ms"] = std::round(s.mean_ms * 1000.0) / 1000.0;
  j["min_ms"] = std::round(s.min_ms * 1000.0) / 1000.0;
  j["max_ms"] = std::round(s.max_ms * 1000.0) / 1000.0;
  (void)decimals;
  return j;
}

template <typename Fn>
void bench_loop(int runs, Fn&& fn, std::vector<double>* out_ms) {
  out_ms->reserve(static_cast<size_t>(runs));
  for (int i = 0; i < runs; ++i) {
    const auto t0 = Clock::now();
    fn();
    out_ms->push_back(ms_between(t0, Clock::now()));
  }
}

std::string format_ms(const TimingStats& s) {
  char buf[128];
  std::snprintf(buf, sizeof(buf), "median %.3f ms  p95 %.3f ms  mean %.3f ms (n=%d)", s.median_ms,
                s.p95_ms, s.mean_ms, s.n);
  return buf;
}

fs::path find_fixture_root() {
  const fs::path rel = fs::path("tests") / "fixtures";
  const std::vector<fs::path> candidates = {
      fs::current_path() / rel,
      fs::current_path().parent_path() / rel,
      app_root() / rel,
      app_root().parent_path() / rel,
  };
  for (const auto& c : candidates) {
    std::error_code ec;
    if (fs::is_directory(c / "screenshots", ec) && fs::is_directory(c / "templates", ec)) {
      return c;
    }
  }
  return {};
}

std::string trim_ws(std::string s) {
  size_t b = 0;
  size_t e = s.size();
  auto ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (b < e && ws(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && ws(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

// ------------------------------------------------------------------ transport

Json bench_transport(const Config& cfg, int runs, const std::string& serial_arg,
                     const std::string& only_serial) {
  Json out = Json::object();
  out["runs_requested"] = runs;
  out["note"] = "shell echo hi is used as a tap/command-latency proxy; no input events are sent";

  std::string adb_exe_utf8;
  try {
    adb_exe_utf8 = path_to_utf8(cfg.adb_path());
  } catch (const std::exception& e) {
    out["adb_exe_error"] = e.what();
  }

  AdbClient client("127.0.0.1", 0);

  // Proxy benchmark that works even without a connected emulator/device:
  // host:devices over the ADB server socket vs spawning `adb.exe devices`.
  {
    Json proxy = Json::object();
    const int proxy_runs = std::min(std::max(runs, 1), 50);
    proxy["runs"] = proxy_runs;
    if (!adb_exe_utf8.empty()) {
      try {
        std::vector<double> ms;
        for (int i = 0; i < 2; ++i) client.devices(10.0);
        bench_loop(proxy_runs, [&] { client.devices(10.0); }, &ms);
        proxy["socket_host_devices"] = stats_json(summarize(ms));
      } catch (const std::exception& e) {
        proxy["socket_host_devices"] = Json::object({{"error", e.what()}});
      }
      try {
        std::vector<double> ms;
        bench_loop(
            proxy_runs,
            [&] {
              const ProcessResult r = run_process(path_from_utf8(adb_exe_utf8), {"devices"}, 10.0);
              if (r.timed_out || r.exit_code != 0) {
                throw std::runtime_error(r.timed_out ? "adb devices timed out" : "adb devices failed");
              }
            },
            &ms);
        proxy["spawn_adb_devices"] = stats_json(summarize(ms));
      } catch (const std::exception& e) {
        proxy["spawn_adb_devices"] = Json::object({{"error", e.what()}});
      }
    }
    out["adb_server_devices_proxy"] = proxy;
  }

  // Pick a device serial in "device" state.
  std::string serial = serial_arg.empty() ? only_serial : serial_arg;
  if (serial.empty()) {
    try {
      for (const auto& [name, state] : client.devices(5.0)) {
        if (state == "device") {
          serial = name;
          break;
        }
      }
    } catch (const std::exception&) {
    }
  }
  out["device_serial"] = serial.empty() ? Json(nullptr) : Json(serial);

  if (serial.empty()) {
    out["available"] = false;
    out["reason"] = "no ADB device in 'device' state; shell/screencap/foreground skipped";
    return out;
  }

  out["available"] = true;

  if (adb_exe_utf8.empty()) {
    out["reason"] = "adb.exe not found; process-side benchmarks skipped";
    return out;
  }
  const fs::path adb_exe = path_from_utf8(adb_exe_utf8);

  // ---- shell echo hi: socket vs spawn adb.exe ----
  {
    Json shell = Json::object();
    const int shell_runs = std::max(runs, 1);
    shell["runs"] = shell_runs;
    try {
      std::vector<double> ms;
      std::string sample;
      for (int i = 0; i < 2; ++i) client.shell(serial, "echo hi", 10.0);
      bench_loop(
          shell_runs,
          [&] {
            sample = trim_ws(client.shell(serial, "echo hi", 10.0));
          },
          &ms);
      shell["socket"] = stats_json(summarize(ms));
      shell["socket_sample"] = sample;
    } catch (const std::exception& e) {
      shell["socket"] = Json::object({{"error", e.what()}});
    }
    try {
      std::vector<double> ms;
      std::string sample;
      bench_loop(
          shell_runs,
          [&] {
            const ProcessResult r =
                run_process(adb_exe, {"-s", serial, "shell", "echo hi"}, 10.0);
            if (r.timed_out || r.exit_code != 0) {
              throw std::runtime_error(r.timed_out ? "spawn shell timed out" : "spawn shell failed");
            }
            sample = trim_ws(utf8_lossy(r.stdout_data));
          },
          &ms);
      shell["spawn"] = stats_json(summarize(ms));
      shell["spawn_sample"] = sample;
    } catch (const std::exception& e) {
      shell["spawn"] = Json::object({{"error", e.what()}});
    }
    if (shell.contains("socket") && shell.contains("spawn") && shell["socket"].is_object() &&
        shell["spawn"].is_object() && shell["socket"].contains("median_ms") &&
        shell["spawn"].contains("median_ms")) {
      const double med_s = shell["socket"]["median_ms"].get<double>();
      const double med_p = shell["spawn"]["median_ms"].get<double>();
      if (med_p > 0.0) {
        shell["ratio_socket_over_spawn"] = std::round((med_s / med_p) * 1000.0) / 1000.0;
      }
    }
    out["shell_echo_hi"] = shell;
  }

  // ---- foreground_package: socket vs process ----
  {
    Json fg = Json::object();
    const int fg_runs = std::max(1, std::min(runs, 50));
    fg["runs"] = fg_runs;
    Config cfg_sock = cfg;
    cfg_sock.adb_transport = "socket";
    Config cfg_proc = cfg;
    cfg_proc.adb_transport = "process";
    try {
      MumuDevice dev(cfg_sock, serial);
      std::vector<double> ms;
      std::string sample;
      bench_loop(
          fg_runs,
          [&] {
            sample = dev.foreground_package();
          },
          &ms);
      fg["socket"] = stats_json(summarize(ms));
      fg["socket_sample"] = sample;
    } catch (const std::exception& e) {
      fg["socket"] = Json::object({{"error", e.what()}});
    }
    try {
      MumuDevice dev(cfg_proc, serial);
      std::vector<double> ms;
      std::string sample;
      bench_loop(
          fg_runs,
          [&] {
            sample = dev.foreground_package();
          },
          &ms);
      fg["spawn"] = stats_json(summarize(ms));
      fg["spawn_sample"] = sample;
    } catch (const std::exception& e) {
      fg["spawn"] = Json::object({{"error", e.what()}});
    }
    out["foreground_package"] = fg;
  }

  // ---- raw screencap: socket vs process (capped because adbd capture is slow) ----
  {
    Json sc = Json::object();
    const int sc_runs = std::max(1, std::min(runs, 10));
    sc["runs"] = sc_runs;
    Config cfg_sock = cfg;
    cfg_sock.adb_transport = "socket";
    Config cfg_proc = cfg;
    cfg_proc.adb_transport = "process";
    for (const char* side : {"socket", "spawn"}) {
      try {
        MumuDevice dev(std::string(side) == "socket" ? cfg_sock : cfg_proc, serial);
        std::vector<double> ms;
        double raw_bytes = 0.0;
        int width = 0;
        int height = 0;
        bench_loop(
            sc_runs,
            [&] {
              const cv::Mat img = dev.screenshot();
              width = img.cols;
              height = img.rows;
              raw_bytes = 16.0 + static_cast<double>(width) * static_cast<double>(height) * 4.0;
            },
            &ms);
        const TimingStats stats = summarize(ms);
        Json entry = stats_json(stats);
        entry["width"] = width;
        entry["height"] = height;
        entry["raw_bytes"] = raw_bytes;
        if (stats.median_ms > 0.0) {
          entry["median_mb_per_s"] =
              std::round((raw_bytes / (stats.median_ms / 1000.0) / (1024.0 * 1024.0)) * 100.0) / 100.0;
        }
        sc[side] = entry;
      } catch (const std::exception& e) {
        sc[side] = Json::object({{"error", e.what()}});
      }
    }
    if (sc.contains("socket") && sc.contains("spawn") && sc["socket"].is_object() &&
        sc["spawn"].is_object() && sc["socket"].contains("median_ms") &&
        sc["spawn"].contains("median_ms")) {
      const double med_s = sc["socket"]["median_ms"].get<double>();
      const double med_p = sc["spawn"]["median_ms"].get<double>();
      if (med_p > 0.0) {
        sc["saved_pct_socket_vs_spawn"] =
            std::round((1.0 - med_s / med_p) * 1000.0) / 10.0;
      }
    }
    out["screencap"] = sc;
  }

  return out;
}

// ------------------------------------------------------------------ vision

struct VisionBenchResult {
  Json json;
  bool available = false;
};

VisionBenchResult bench_vision(const Config& cfg, int runs, const std::string& source_arg) {
  VisionBenchResult out;
  out.json = Json::object();

  const fs::path fixtures = find_fixture_root();
  fs::path templates = fixtures.empty() ? cfg.templates_path() : fixtures / "templates";
  fs::path source;
  if (!source_arg.empty()) {
    source = path_from_utf8(source_arg);
  } else if (!fixtures.empty()) {
    source = fixtures / "screenshots" / "evcap_5_08.png";
  }
  std::error_code ec;
  if (!fs::is_directory(templates, ec) || !fs::is_regular_file(source, ec)) {
    out.json["available"] = false;
    out.json["reason"] =
        "fixtures not found (expected tests/fixtures or pass --source PATH with templates)";
    return out;
  }
  auto img_opt = imread_unicode(source, cv::IMREAD_COLOR);
  if (!img_opt || img_opt->empty()) {
    out.json["available"] = false;
    out.json["reason"] = "cannot read source image " + path_to_utf8(source);
    return out;
  }
  const cv::Mat img = *img_opt;
  out.available = true;

  out.json["available"] = true;
  out.json["templates_dir"] = path_to_utf8(templates);
  out.json["source"] = path_to_utf8(source);
  out.json["width"] = img.cols;
  out.json["height"] = img.rows;
  out.json["runs"] = runs;
  out.json["workers_auto"] = Vision(templates, 0.82, 0).effective_workers();

  struct TplCase {
    std::string label;
    std::string name;
    std::optional<Vision::Region> region;
  };
  const auto full = Vision::Region{0, 0, img.cols, img.rows};
  std::vector<TplCase> cases = {
      {"interact_pill (rgb + region)", "interact_pill", std::nullopt},
      {"menu_open_btn (rgb + region)", "menu_open_btn", std::nullopt},
      {"popup_close (gray full-screen)", "popup_close", std::nullopt},
      {"auto_label_on (white_text + region)", "auto_label_on", std::nullopt},
      {"generic_back_arrow (white_text + region)", "generic_back_arrow", std::nullopt},
      {"quest_hud_guide_label (masked full-screen)", "quest_hud_guide_label", full},
      {"attack_btn (rgb + region)", "attack_btn", std::nullopt},
  };

  // Only benchmark templates that exist in the selected template directory.
  std::vector<TplCase> active_cases;
  for (const auto& c : cases) {
    if (fs::is_regular_file(templates / (c.name + ".png"), ec)) active_cases.push_back(c);
  }

  Vision single_vision(templates, 0.82, 1);  // legacy serial, no frame cache
  Json singles = Json::array();
  const int single_runs = std::max(runs, 1);
  for (const auto& c : active_cases) {
    try {
      (void)single_vision.load(c.name);
      single_vision.find(img, c.name, 0.0, c.region);  // warmup
      std::vector<double> ms;
      std::optional<Match> last;
      bench_loop(
          single_runs,
          [&] { last = single_vision.find(img, c.name, 0.0, c.region); },
          &ms);
      const TimingStats stats = summarize(ms);
      Json entry = stats_json(stats);
      entry["label"] = c.label;
      entry["template"] = c.name;
      entry["matched"] = last.has_value();
      if (last) {
        entry["score"] = std::round(last->score * 1e6) / 1e6;
        entry["x"] = last->x;
        entry["y"] = last->y;
      }
      singles.push_back(entry);
    } catch (const std::exception& e) {
      singles.push_back(Json::object({{"label", c.label}, {"error", e.what()}}));
    }
  }
  out.json["single_template"] = singles;

  // Batch priority search (find_any) over all active fixture template names.
  std::vector<std::string> batch_names;
  for (const auto& c : active_cases) batch_names.push_back(c.name);
  if (!batch_names.empty()) {
    const int batch_runs = std::max(1, std::min(runs, 30));
    auto run_batch = [&](const cv::Mat& screen, const std::string& label) {
      Vision serial_vision(templates, 0.82, 1);
      Vision parallel_vision(templates, 0.82, 0);
      for (const auto& name : batch_names) (void)serial_vision.load(name);
      serial_vision.find_any(screen, batch_names);  // warmup caches load
      parallel_vision.find_any(screen, batch_names);

      std::vector<double> ms_serial;
      std::vector<double> ms_parallel;
      std::optional<Match> last_serial;
      std::optional<Match> last_parallel;
      bench_loop(
          batch_runs,
          [&] { last_serial = serial_vision.find_any(screen, batch_names); },
          &ms_serial);
      bench_loop(
          batch_runs,
          [&] {
            parallel_vision.set_frame(screen);  // fresh frame -> no frame-cache hits
            last_parallel = parallel_vision.find_any(screen, batch_names);
          },
          &ms_parallel);
      Json batch = Json::object();
      batch["label"] = label;
      batch["templates"] = batch_names;
      batch["serial"] = stats_json(summarize(ms_serial));
      batch["parallel"] = stats_json(summarize(ms_parallel));
      if (last_serial) batch["serial_match"] = last_serial->name;
      if (last_parallel) batch["parallel_match"] = last_parallel->name;
      bool same = last_serial.has_value() == last_parallel.has_value();
      if (same && last_serial) {
        same = last_serial->name == last_parallel->name && last_serial->x == last_parallel->x &&
               last_serial->y == last_parallel->y && last_serial->score == last_parallel->score;
      }
      batch["same_result"] = same;
      const double med_par = batch["parallel"]["median_ms"].get<double>();
      const double med_ser = batch["serial"]["median_ms"].get<double>();
      if (med_ser > 0.0) {
        batch["speedup"] = std::round((med_ser / med_par) * 100.0) / 100.0;
      }
      return batch;
    };

    out.json["batch_find_any"] = run_batch(img, "source (may hit early in priority order)");

    // A second workload where no template matches (full scan of the list),
    // which is the common idle-loop case for batch priority search.
    const fs::path idle_path = fixtures / "screenshots" / "login_state.png";
    if (source_arg.empty() && fs::is_regular_file(idle_path, ec)) {
      auto idle_img = imread_unicode(idle_path, cv::IMREAD_COLOR);
      if (idle_img && !idle_img->empty()) {
        out.json["batch_find_any_full_scan"] =
            run_batch(*idle_img, "login_state.png (no early hit, full list scan)");
        out.json["batch_find_any_full_scan"]["source"] = path_to_utf8(idle_path);
      }
    }

    // Frame-cache repeat hit: same frame, same templates after warm cache.
    Vision cached_vision(templates, 0.82, 0);
    cached_vision.set_frame(img);
    cached_vision.find_any(img, batch_names);  // populate cache
    std::vector<double> ms_cached;
    bench_loop(
        batch_runs,
        [&] { (void)cached_vision.find_any(img, batch_names); },
        &ms_cached);
    Json cache_entry = stats_json(summarize(ms_cached));
    cache_entry["templates"] = batch_names;
    out.json["frame_cache_repeat"] = cache_entry;
  }
  return out;
}

// ------------------------------------------------------------------ OCR

Json bench_ocr(int runs) {
  Json out = Json::object();
  const fs::path fixtures = find_fixture_root();
  fs::path img_path = fixtures.empty() ? fs::path()
                                       : fixtures / "screenshots" / "login_state.png";
  fs::path script = app_root() / "bot" / "ocr.ps1";
  std::error_code ec;
  if (!fs::is_regular_file(script, ec)) {
    const fs::path alt = fs::current_path() / "dist" / "bot" / "ocr.ps1";
    if (fs::is_regular_file(alt, ec)) script = alt;
  }
  if (!fs::is_regular_file(img_path, ec)) {
    out["available"] = false;
    out["reason"] = "tests/fixtures/screenshots/login_state.png not found";
    return out;
  }
  if (!fs::is_regular_file(script, ec)) {
    out["available"] = false;
    out["reason"] = "ocr.ps1 not found";
    return out;
  }
  auto img_opt = imread_unicode(img_path, cv::IMREAD_COLOR);
  if (!img_opt || img_opt->empty()) {
    out["available"] = false;
    out["reason"] = "cannot read OCR fixture";
    return out;
  }
  out["available"] = true;
  out["image"] = path_to_utf8(img_path);

  auto line_to_json = [](const OcrLine& line) {
    Json j = Json::object();
    j["text"] = line.text;
    j["x"] = line.x;
    j["y"] = line.y;
    j["w"] = line.w;
    j["h"] = line.h;
    return j;
  };

  OcrEngine ps("powershell", script);
  const int ps_runs = 2;
  std::vector<double> ms_ps;
  std::vector<OcrLine> lines_ps;
  try {
    bench_loop(
        ps_runs,
        [&] {
          lines_ps = ps.recognize_powershell(*img_opt, 20.0);
          if (lines_ps.empty() && !ps.last_error().empty()) {
            throw std::runtime_error(ps.last_error());
          }
        },
        &ms_ps);
    Json entry = stats_json(summarize(ms_ps));
    entry["runs"] = ps_runs;
    entry["lines"] = static_cast<int>(lines_ps.size());
    Json arr = Json::array();
    for (const auto& l : lines_ps) arr.push_back(line_to_json(l));
    entry["result"] = arr;
    out["powershell"] = entry;
  } catch (const std::exception& e) {
    out["powershell"] = Json::object({{"error", e.what()}});
  }

  OcrEngine rt("winrt", script);
  const int rt_runs = std::max(3, std::min(std::max(runs, 3), 20));
  std::vector<double> ms_rt;
  std::vector<OcrLine> lines_rt;
  try {
    std::string rt_error;
    bench_loop(
        rt_runs,
        [&] {
          lines_rt = rt.recognize_winrt(*img_opt);
          rt_error = rt.last_error();
        },
        &ms_rt);
    Json entry = stats_json(summarize(ms_rt));
    entry["runs"] = rt_runs;
    entry["lines"] = static_cast<int>(lines_rt.size());
    if (!rt_error.empty()) entry["last_error"] = rt_error;
    Json arr = Json::array();
    for (const auto& l : lines_rt) arr.push_back(line_to_json(l));
    entry["result"] = arr;
    out["winrt"] = entry;
  } catch (const std::exception& e) {
    out["winrt"] = Json::object({{"error", e.what()}});
  }

  // Compare the two backends line by line.
  const bool both_ok = out.contains("powershell") && out["powershell"].is_object() &&
                       out["powershell"].contains("lines") && out.contains("winrt") &&
                       out["winrt"].is_object() && out["winrt"].contains("lines");
  if (both_ok) {
    bool equal = lines_ps.size() == lines_rt.size();
    if (equal) {
      for (size_t i = 0; i < lines_ps.size(); ++i) {
        if (lines_ps[i].text != lines_rt[i].text || lines_ps[i].x != lines_rt[i].x ||
            lines_ps[i].y != lines_rt[i].y || lines_ps[i].w != lines_rt[i].w ||
            lines_ps[i].h != lines_rt[i].h) {
          equal = false;
          break;
        }
      }
    }
    out["results_equal"] = equal;
    if (out["powershell"].contains("median_ms") && out["winrt"].contains("median_ms")) {
      const double med_ps = out["powershell"]["median_ms"].get<double>();
      const double med_rt = out["winrt"]["median_ms"].get<double>();
      if (med_rt > 0.0) {
        out["speedup"] = std::round((med_ps / med_rt) * 10.0) / 10.0;
      }
    }
  }
  return out;
}

void print_stats_line(const char* indent, const char* label, const Json& stats) {
  if (!stats.is_object()) return;
  if (stats.contains("error")) {
    std::printf("%s%-28s error: %s\n", indent, label, stats["error"].get<std::string>().c_str());
    return;
  }
  if (!stats.contains("median_ms")) return;
  std::printf("%s%-28s median %8.3f ms  p95 %8.3f ms  mean %8.3f ms  (n=%d)\n", indent, label,
              stats["median_ms"].get<double>(), stats["p95_ms"].get<double>(),
              stats["mean_ms"].get<double>(), stats["n"].get<int>());
}

void print_report(const Json& result) {
  std::printf("Phase 6 microbenchmarks (runs=%d)\n", result["meta"]["runs"].get<int>());
  std::printf("CPU hardware threads: %u\n", result["meta"]["hardware_threads"].get<unsigned>());

  std::printf("\n== ADB transport ==\n");
  const Json& t = result["transport"];
  if (t.contains("adb_server_devices_proxy")) {
    const Json& p = t["adb_server_devices_proxy"];
    std::printf("  proxy (no device needed):\n");
    if (p.contains("socket_host_devices"))
      print_stats_line("    ", "socket host:devices", p["socket_host_devices"]);
    if (p.contains("spawn_adb_devices"))
      print_stats_line("    ", "spawn adb.exe devices", p["spawn_adb_devices"]);
  }
  if (t.value("available", false)) {
    std::printf("  device: %s\n", t["device_serial"].get<std::string>().c_str());
    if (t.contains("shell_echo_hi")) {
      const Json& s = t["shell_echo_hi"];
      std::printf("  shell \"echo hi\" (tap/command proxy):\n");
      print_stats_line("    ", "socket", s["socket"]);
      print_stats_line("    ", "spawn adb.exe", s["spawn"]);
      if (s.contains("ratio_socket_over_spawn"))
        std::printf("    ratio socket/spawn: %.3f\n", s["ratio_socket_over_spawn"].get<double>());
    }
    if (t.contains("foreground_package")) {
      const Json& f = t["foreground_package"];
      std::printf("  foreground_package():\n");
      print_stats_line("    ", "socket", f["socket"]);
      print_stats_line("    ", "spawn adb.exe", f["spawn"]);
    }
    if (t.contains("screencap")) {
      const Json& s = t["screencap"];
      std::printf("  raw screencap():\n");
      print_stats_line("    ", "socket", s["socket"]);
      print_stats_line("    ", "spawn adb.exe", s["spawn"]);
      if (s.contains("socket") && s["socket"].contains("median_mb_per_s"))
        std::printf("    socket  %.2f MB/s (%dx%d)\n", s["socket"]["median_mb_per_s"].get<double>(),
                    s["socket"]["width"].get<int>(), s["socket"]["height"].get<int>());
      if (s.contains("spawn") && s["spawn"].contains("median_mb_per_s"))
        std::printf("    spawn   %.2f MB/s (%dx%d)\n", s["spawn"]["median_mb_per_s"].get<double>(),
                    s["spawn"]["width"].get<int>(), s["spawn"]["height"].get<int>());
      if (s.contains("saved_pct_socket_vs_spawn"))
        std::printf("    socket change vs spawn: %.1f%%\n",
                    s["saved_pct_socket_vs_spawn"].get<double>());
    }
  } else if (t.contains("reason")) {
    std::printf("  skipped: %s\n", t["reason"].get<std::string>().c_str());
  }

  std::printf("\n== Vision ==\n");
  const Json& v = result["vision"];
  if (v.value("available", false)) {
    std::printf("  fixtures: %s (%dx%d), templates=%s, workers(auto)=%d\n",
                v["source"].get<std::string>().c_str(), v["width"].get<int>(),
                v["height"].get<int>(), v["templates_dir"].get<std::string>().c_str(),
                v["workers_auto"].get<int>());
    std::printf("  single template (legacy serial, no cache):\n");
    for (const auto& e : v["single_template"]) {
      if (e.contains("error")) {
        std::printf("    %-42s error: %s\n", e["label"].get<std::string>().c_str(),
                    e["error"].get<std::string>().c_str());
        continue;
      }
      std::printf("    %-42s median %7.3f ms  p95 %7.3f ms  score %.4f %s\n",
                  e["label"].get<std::string>().c_str(), e["median_ms"].get<double>(),
                  e["p95_ms"].get<double>(), e.value("score", 0.0),
                  e.value("matched", false) ? "" : "(no match)");
    }
    for (const char* key : {"batch_find_any", "batch_find_any_full_scan"}) {
      if (!v.contains(key)) continue;
      const Json& b = v[key];
      std::printf("  batch find_any - %s (%d templates):\n", b["label"].get<std::string>().c_str(),
                  static_cast<int>(b["templates"].size()));
      print_stats_line("    ", "serial (match_threads=1)", b["serial"]);
      print_stats_line("    ", "parallel (match_threads=0)", b["parallel"]);
      if (b.contains("speedup"))
        std::printf("    speedup: %.2fx  same_result=%s  match=%s\n", b["speedup"].get<double>(),
                    b.value("same_result", false) ? "true" : "false",
                    b.value("parallel_match", std::string("none")).c_str());
    }
    if (v.contains("frame_cache_repeat")) {
      print_stats_line("  ", "frame cache repeat hit", v["frame_cache_repeat"]);
    }
  } else {
    std::printf("  skipped: %s\n", v.value("reason", std::string("unavailable")).c_str());
  }

  std::printf("\n== OCR (login_state.png) ==\n");
  const Json& o = result["ocr"];
  if (o.value("available", false)) {
    print_stats_line("  ", "WinRT (in-process)", o["winrt"]);
    print_stats_line("  ", "PowerShell (ocr.ps1)", o["powershell"]);
    if (o.contains("speedup"))
      std::printf("  speedup: %.1fx  results_equal=%s\n", o["speedup"].get<double>(),
                  o.value("results_equal", false) ? "true" : "false");
  } else {
    std::printf("  skipped: %s\n", o.value("reason", std::string("unavailable")).c_str());
  }
}

}  // namespace

int bench_main(const std::vector<std::string>& args) {
  int runs = 30;
  bool json = false;
  std::string source;
  std::string serial;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& tok = args[i];
    if (tok == "-h" || tok == "--help") {
      std::printf(
          "usage: hail-hydra bench [-h] [--runs N] [--json] [--source PATH] [--serial SERIAL]\n\n"
          "Phase 6 microbenchmarks (dev-only): ADB transport, template matching, OCR\n\n"
          "options:\n"
          "  --runs N        จำนวนรอบของ transport/vision (ค่าเริ่มต้น 30)\n"
          "  --json          พิมพ์ผลเป็น JSON อย่างเดียว\n"
          "  --source PATH   ภาพหน้าจอที่ใช้ benchmark vision (ค่าเริ่มต้น tests/fixtures)\n"
          "  --serial SERIAL ADB serial ของอุปกรณ์ (ค่าเริ่มต้นเลือกจาก host:devices)\n");
      return 0;
    }
    if (tok == "--json") {
      json = true;
    } else if (tok == "--runs" && i + 1 < args.size()) {
      try {
        runs = std::stoi(args[++i]);
      } catch (...) {
        std::fprintf(stderr, "hail-hydra: error: argument --runs: invalid int value\n");
        return 2;
      }
      if (runs < 1) {
        std::fprintf(stderr, "hail-hydra: error: --runs ต้องมากกว่าหรือเท่ากับ 1\n");
        return 2;
      }
    } else if (tok == "--source" && i + 1 < args.size()) {
      source = args[++i];
    } else if (tok == "--serial" && i + 1 < args.size()) {
      serial = args[++i];
    } else {
      std::fprintf(stderr, "hail-hydra: error: unrecognized arguments: %s\n", tok.c_str());
      return 2;
    }
  }

  Config cfg = Config::load();
  Json result = Json::object();
  result["meta"] = Json::object({{"runs", runs},
                                 {"hardware_threads", std::thread::hardware_concurrency()},
                                 {"platform", "windows-x64"}});
  result["transport"] = bench_transport(cfg, runs, serial, "");
  result["vision"] = bench_vision(cfg, runs, source).json;
  result["ocr"] = bench_ocr(runs);

  if (json) {
    std::printf("%s", json_dump_pretty(result).c_str());
  } else {
    print_report(result);
  }
  return 0;
}

}  // namespace hail_hydra
