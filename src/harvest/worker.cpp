#include "harvest/worker.h"

#include "bot/engine.h"
#include "core/config.h"
#include "core/logging.h"
#include "core/paths.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "device/device_error.h"
#include "device/mumu_device.h"
#include "harvest/ipc.h"
#include "harvest/items.h"
#include "harvest/logic.h"
#include "harvest/settings.h"
#include "vision/vision.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>
#include <stdexcept>

namespace hail_hydra {

namespace {

void print_worker_usage(std::FILE* out) {
  std::fprintf(
      out,
      "usage: hail-hydra harvest-worker [-h] [--instance INSTANCE] [--adb-port ADB_PORT]\n"
      "                                 [--item ITEM] [--max-cycles MAX_CYCLES]\n"
      "                                 [--continuous] [--config CONFIG] [--dry-run]\n");
}

void print_worker_help() {
  print_worker_usage(stdout);
  std::printf(
      "\n"
      "Hail Hydra — Harvest worker (separate process)\n"
      "\n"
      "options:\n"
      "  -h, --help            show this help message and exit\n"
      "  --instance INSTANCE   override MuMu instance จาก config\n"
      "  --adb-port ADB_PORT   override ADB port\n"
      "  --item ITEM           override selected item เช่น collect/herb_01\n"
      "  --max-cycles MAX_CYCLES\n"
      "                        override จำนวนรอบ\n"
      "  --continuous          override ให้วนไม่จำกัดรอบ\n"
      "  --config CONFIG       path ของ harvest config (default\n"
      "                        modes/harvest/config.json)\n"
      "  --dry-run             ตรวจ config/templates แล้วจบ ไม่ต่อ MuMu\n");
}

std::string strip_ws(const std::string& s) {
  const char* ws = " \t\r\n\v\f";
  const size_t first = s.find_first_not_of(ws);
  if (first == std::string::npos) return {};
  const size_t last = s.find_last_not_of(ws);
  return s.substr(first, last - first + 1);
}

std::optional<int> parse_cli_int(const std::string& raw) {
  const std::string s = strip_ws(raw);
  if (s.empty()) return std::nullopt;
  size_t i = 0;
  bool neg = false;
  if (s[i] == '+' || s[i] == '-') {
    neg = s[i] == '-';
    ++i;
  }
  if (i >= s.size()) return std::nullopt;
  long long value = 0;
  bool any = false;
  for (; i < s.size(); ++i) {
    const char c = s[i];
    if (c == '_') {
      if (!any) return std::nullopt;
      continue;
    }
    if (c < '0' || c > '9') return std::nullopt;
    any = true;
    const int digit = c - '0';
    if (value > (std::numeric_limits<long long>::max() - digit) / 10) {
      value = std::numeric_limits<long long>::max();
    } else {
      value = value * 10 + digit;
    }
  }
  if (!any) return std::nullopt;
  if (neg) value = -value;
  if (value > std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
  if (value < std::numeric_limits<int>::min()) return std::numeric_limits<int>::min();
  return static_cast<int>(value);
}

bool looks_like_option(const std::string& tok) {
  if (tok.size() < 2 || tok[0] != '-') return false;
  if (tok == "--") return true;
  // Negative numbers are values for numeric options.
  if (tok[1] >= '0' && tok[1] <= '9') return false;
  return true;
}

// Returns false when parsing ended with help (exit 0) or an error (exit 2).
bool parse_worker_args(const std::vector<std::string>& argv, HarvestWorkerArgs* out,
                       int* exit_code) {
  *exit_code = 0;
  for (const auto& tok : argv) {
    if (tok == "-h" || tok == "--help") {
      print_worker_help();
      return false;
    }
  }
  auto fail = [&](const std::string& message) {
    print_worker_usage(stderr);
    std::fprintf(stderr, "hail-hydra harvest-worker: error: %s\n", message.c_str());
    *exit_code = 2;
    return false;
  };

  HarvestWorkerArgs args;
  for (size_t i = 0; i < argv.size(); ++i) {
    const std::string& tok = argv[i];
    if (tok.rfind("--", 0) == 0) {
      std::string name = tok;
      std::string inline_value;
      bool has_inline = false;
      const size_t eq = tok.find('=');
      if (eq != std::string::npos) {
        name = tok.substr(0, eq);
        inline_value = tok.substr(eq + 1);
        has_inline = true;
      }

      const bool is_flag = name == "--continuous" || name == "--dry-run";
      const bool is_value = name == "--instance" || name == "--adb-port" ||
                            name == "--item" || name == "--max-cycles" ||
                            name == "--config";
      if (!is_flag && !is_value) {
        return fail("unrecognized arguments: " + tok);
      }
      if (is_flag) {
        if (has_inline) {
          return fail("argument " + name + ": ignored explicit argument '" + inline_value + "'");
        }
        if (name == "--continuous") args.continuous = true;
        else args.dry_run = true;
        continue;
      }

      std::string value;
      if (has_inline) {
        value = inline_value;
      } else {
        if (i + 1 >= argv.size() || looks_like_option(argv[i + 1])) {
          return fail("argument " + name + ": expected one argument");
        }
        value = argv[++i];
      }
      if (name == "--instance") {
        auto v = parse_cli_int(value);
        if (!v) return fail("argument --instance: invalid int value: '" + value + "'");
        args.instance = *v;
      } else if (name == "--adb-port") {
        auto v = parse_cli_int(value);
        if (!v) return fail("argument --adb-port: invalid int value: '" + value + "'");
        args.adb_port = *v;
      } else if (name == "--item") {
        args.item = value;
      } else if (name == "--max-cycles") {
        auto v = parse_cli_int(value);
        if (!v) return fail("argument --max-cycles: invalid int value: '" + value + "'");
        args.max_cycles = *v;
      } else if (name == "--config") {
        args.config = value;
      }
    } else {
      return fail("unrecognized arguments: " + tok);
    }
  }
  *out = std::move(args);
  return true;
}

class MumuHarvestDevice : public HarvestDevice {
 public:
  explicit MumuHarvestDevice(MumuDevice& device) : device_(device) {}
  void tap(int x, int y) override { device_.tap(x, y); }
  cv::Mat screenshot() override { return device_.screenshot(); }
  std::string foreground_package() override { return device_.foreground_package(); }
  void start_app() override { device_.start_app(); }

 private:
  MumuDevice& device_;
};

class VisionHarvestAdapter : public HarvestVision {
 public:
  explicit VisionHarvestAdapter(Vision& vision) : vision_(vision) {}
  bool exists(const std::string& name) override { return vision_.exists(name); }
  std::optional<Match> find(const cv::Mat& screen, const std::string& name) override {
    return vision_.find(screen, name);
  }
  std::optional<Match> find_scaled(const cv::Mat& screen, const std::string& name, double scale,
                                   double threshold, int x1, int y1, int x2, int y2) override {
    Vision::Region region{x1, y1, x2, y2};
    return vision_.find_scaled(screen, name, scale, threshold, region);
  }
  std::vector<Match> find_all(const cv::Mat& screen, const std::string& name, int x1, int y1,
                              int x2, int y2, int limit) override {
    Vision::Region region{x1, y1, x2, y2};
    return vision_.find_all(screen, name, std::nullopt, region, limit, 0.3);
  }
  double glyph_error(const cv::Mat& screen, const std::string& name, int x1, int y1, int x2,
                     int y2) override {
    Vision::Region region{x1, y1, x2, y2};
    return vision_.glyph_error(screen, name, region);
  }
  std::optional<std::pair<int, int>> click_offset(const std::string& name) override {
    return vision_.click_offset(name);
  }
  std::filesystem::path templates_dir() const override { return vision_.templates_dir(); }

 private:
  Vision& vision_;
};

class OcrHarvestAdapter : public HarvestOcr {
 public:
  explicit OcrHarvestAdapter(OcrEngine& engine) : engine_(engine) {}
  std::vector<OcrLine> recognize(const cv::Mat& image) override { return engine_.recognize(image); }

 private:
  OcrEngine& engine_;
};

Json opt_json_str(const std::optional<std::string>& value) {
  if (value) return Json(*value);
  return Json(nullptr);
}

}  // namespace

// ---------------------------------------------------------------- StatusWriter

StatusWriter::StatusWriter(const HarvestPaths& paths) : paths_(paths) {
  data_ = Json::object();
  data_["pid"] = static_cast<int>(GetCurrentProcessId());
  data_["state"] = "starting";
  data_["message"] = "กำลังเริ่ม worker...";
  data_["cycles"] = 0;
  data_["selected_item"] = nullptr;
  data_["instance"] = nullptr;
  data_["error"] = nullptr;
  data_["heartbeat"] = now_sec();
}

StatusWriter::~StatusWriter() { stop(); }

void StatusWriter::update(const Json& changes) {
  Json snapshot;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (changes.is_object()) {
      for (auto it = changes.begin(); it != changes.end(); ++it) {
        data_[it.key()] = it.value();
      }
      if (changes.contains("state") && changes["state"] != "error") {
        if (changes.contains("error")) {
          data_["error"] = changes["error"];
        } else {
          data_["error"] = nullptr;
        }
      }
    }
    data_["heartbeat"] = now_sec();
    snapshot = data_;
  }
  write_status(paths_.status(), snapshot);
}

void StatusWriter::heartbeat_loop() {
  std::unique_lock<std::mutex> lock(mutex_);
  while (!stop_requested_) {
    if (cv_.wait_for(lock, std::chrono::seconds(1), [this] { return stop_requested_; })) break;
    data_["heartbeat"] = now_sec();
    Json snapshot = data_;
    lock.unlock();
    write_status(paths_.status(), snapshot);
    lock.lock();
  }
}

void StatusWriter::start() {
  update(Json::object({{"state", "starting"}}));
  thread_ = std::thread(&StatusWriter::heartbeat_loop, this);
}

void StatusWriter::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_requested_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

// ---------------------------------------------------------------- logging

void setup_harvest_logging(const HarvestPaths& paths) {
  (void)paths;
  const Config base = Config::load();
  const std::filesystem::path log_dir = base.logs_path();
  std::error_code ec;
  std::filesystem::create_directories(log_dir, ec);
  const std::filesystem::path log_file =
      log_dir / path_from_utf8("harvest_" + local_time_string("%Y%m%d") + ".log");
  Logger& logger = harvest_logger();
  logger.close_file();
  logger.configure_file(log_file, true);
  logger.info("bot.harvest", "เขียน log harvest ที่ " + path_to_utf8(log_file));
}

// ---------------------------------------------------------------- overrides

void apply_worker_overrides(HarvestConfig& hcfg, const HarvestWorkerArgs& args) {
  if (args.instance) hcfg.instance = std::max(0, *args.instance);
  if (args.adb_port) hcfg.adb_port = *args.adb_port;
  if (args.item && !args.item->empty()) hcfg.selected_item = *args.item;
  if (args.max_cycles) {
    hcfg.max_cycles = std::max(1, *args.max_cycles);
    if (!args.continuous) hcfg.continuous = false;
  }
  if (args.continuous) hcfg.continuous = true;
}

// ---------------------------------------------------------------- main

int worker_main(const std::vector<std::string>& argv) {
  HarvestWorkerArgs args;
  int parse_exit = 0;
  if (!parse_worker_args(argv, &args, &parse_exit)) return parse_exit;

  HarvestPaths paths = default_paths();
  if (args.config) {
    const std::filesystem::path cfg_path = path_from_utf8(*args.config);
    std::filesystem::path parent = cfg_path.parent_path();
    if (parent.empty()) parent = L".";
    paths = HarvestPaths::under(parent);
  }
  paths.ensure_dirs();
  setup_harvest_logging(paths);
  Logger& log = harvest_logger();

  HarvestConfig hcfg = load_config(paths.config());
  apply_worker_overrides(hcfg, args);

  auto [selection_ok, selection_msg] = require_valid_selection(hcfg);
  if (!selection_ok) {
    log.error("bot.harvest", "config ไม่ถูกต้อง: " + selection_msg);
    if (!args.dry_run) {
      StatusWriter w(paths);
      Json changes = Json::object();
      changes["state"] = "error";
      changes["message"] = selection_msg;
      changes["error"] = selection_msg;
      w.update(changes);
    }
    return 2;
  }

  const auto missing = missing_templates(hcfg, paths.templates());
  if (!missing.empty()) {
    std::string names;
    for (const auto& name : missing) {
      if (!names.empty()) names += ", ";
      names += name;
    }
    const std::string text = "ไม่พบ template ที่จำเป็น: " + names;
    log.error("bot.harvest", text);
    if (!args.dry_run) {
      StatusWriter w(paths);
      Json changes = Json::object();
      changes["state"] = "error";
      changes["message"] = text;
      changes["error"] = text;
      changes["selected_item"] = opt_json_str(hcfg.selected_item);
      changes["instance"] = hcfg.instance;
      w.update(changes);
    }
    return 2;
  }

  const HarvestItem* item = get_item(hcfg.selected_item);
  if (args.dry_run) {
    log.info("bot.harvest", "dry-run ผ่าน: " + item->label + " (instance=" +
                                std::to_string(hcfg.instance) + ", templates=" +
                                path_to_utf8(paths.templates()) + ")");
    return 0;
  }

  const int current_pid = static_cast<int>(GetCurrentProcessId());
  const auto existing_pid = read_pid(paths.pid_file());
  if (existing_pid && *existing_pid != current_pid && pid_alive(*existing_pid)) {
    log.error("bot.harvest", "มี harvest worker รันอยู่แล้ว (pid " +
                                 std::to_string(*existing_pid) + ") — ไม่อนุญาตให้รันซ้อน");
    return 3;
  }

  write_pid(paths.pid_file(), current_pid);
  StatusWriter status(paths);
  {
    Json changes = Json::object();
    changes["state"] = "starting";
    changes["message"] = "เริ่ม worker: " + item->label + " (instance " +
                         std::to_string(hcfg.instance) + ")";
    changes["selected_item"] = opt_json_str(hcfg.selected_item);
    changes["instance"] = hcfg.instance;
    status.update(changes);
  }
  status.start();
  log.info("bot.harvest", "harvest worker pid=" + std::to_string(current_pid) +
                              " instance=" + std::to_string(hcfg.instance) +
                              " item=" + (hcfg.selected_item ? *hcfg.selected_item : std::string()));

  std::unique_ptr<Config> base_cfg;
  std::unique_ptr<MumuDevice> dev;
  std::unique_ptr<Vision> base_vision;
  std::unique_ptr<Vision> harvest_vision;
  std::unique_ptr<MumuHarvestDevice> device_adapter;
  std::unique_ptr<VisionHarvestAdapter> base_adapter;
  std::unique_ptr<VisionHarvestAdapter> harvest_adapter;
  std::unique_ptr<OcrEngine> harvest_ocr_engine;
  std::unique_ptr<OcrHarvestAdapter> harvest_ocr_adapter;
  std::unique_ptr<RagnarokBot> login_bot;
  std::unique_ptr<HarvestBot> bot;

  int exit_code = 0;
  std::string final_state = "stopped";
  std::string final_message = "หยุดแล้ว";
  try {
    base_cfg = std::make_unique<Config>(Config::load());
    base_cfg->instance = hcfg.instance;
    base_cfg->adb_port = hcfg.adb_port;
    {
      Json changes = Json::object();
      changes["state"] = "connecting";
      changes["message"] =
          "กำลังเชื่อมต่อ MuMu instance " + std::to_string(hcfg.instance) + "...";
      status.update(changes);
    }
    dev = std::make_unique<MumuDevice>(*base_cfg);
    dev->connect(15.0);
    base_vision = std::make_unique<Vision>(base_cfg->templates_path(), base_cfg->match_threshold, base_cfg->match_threads);
    harvest_vision = std::make_unique<Vision>(paths.templates(), base_cfg->match_threshold, base_cfg->match_threads);
    device_adapter = std::make_unique<MumuHarvestDevice>(*dev);
    base_adapter = std::make_unique<VisionHarvestAdapter>(*base_vision);
    harvest_adapter = std::make_unique<VisionHarvestAdapter>(*harvest_vision);
    harvest_ocr_engine = std::make_unique<OcrEngine>(base_cfg->ocr_backend);
    harvest_ocr_adapter = std::make_unique<OcrHarvestAdapter>(*harvest_ocr_engine);

    // Login with Harvest-owned accounts/state just like Quest before starting
    // to harvest. If the game is already in-game this is a no-op.
    {
      Json changes = Json::object();
      changes["state"] = "connecting";
      changes["message"] = "กำลังตรวจสอบ/เข้าสู่ระบบ Harvest...";
      status.update(changes);
    }
    login_bot = std::make_unique<RagnarokBot>(*dev, *base_vision, *base_cfg, log, 0);
    login_bot->set_storage_paths(paths.state(), paths.root);
    std::string login_error;
    const bool login_ok = login_bot->task_login(
        [&paths]() { return stop_requested(paths); }, &login_error);
    bool proceed_harvest = login_ok;
    if (!login_ok) {
      if (!stop_requested(paths)) {
        throw std::runtime_error("login Harvest ไม่สำเร็จ: " +
                                 (login_error.empty() ? std::string("unknown error") : login_error));
      }
      final_message = "หยุดแล้ว (ระหว่างเข้าสู่ระบบ)";
      proceed_harvest = false;
    }

    if (proceed_harvest) {
      // Python quirk preserved (worker.py passes status.update as status_cb, but
      // _StatusWriter.update only accepts **kwargs; HarvestBot._emit calls it
      // positionally with a dict, which raises TypeError and is swallowed by
      // _emit's `except Exception: pass`). Harvest events therefore never reach
      // status.json in Python, and we intentionally mirror that here.
      StatusCallback rejecting_status_cb = [](const Json&) {
        throw std::runtime_error("_StatusWriter.update() takes 1 positional argument but 2 were given");
      };
      bot = std::make_unique<HarvestBot>(*device_adapter, *base_adapter, *base_cfg,
                                         *harvest_adapter, hcfg, rejecting_status_cb,
                                         harvest_ocr_adapter.get());
      std::optional<int> max_cycles;
      if (!hcfg.continuous) max_cycles = std::max(1, hcfg.max_cycles);
      int total_cycles = 0;
      while (!stop_requested(paths)) {
        {
          Json changes = Json::object();
          changes["state"] = "running";
          changes["message"] = "เริ่มเก็บเกี่ยว: " + item->label;
          changes["cycles"] = total_cycles;
          status.update(changes);
        }
        const int cycles =
            bot->task_harvest(max_cycles, [&paths]() { return stop_requested(paths); });
        total_cycles += cycles;
        if (stop_requested(paths)) break;
        if (!bot->vitality_exhausted()) break;

        // Vitality exhausted -> mark this Harvest account done (so GUI
        // Accounts status/progress updates like Quest) then switch account.
        login_bot->mark_current_account_done("harvest_done");
        {
          Json changes = Json::object();
          changes["state"] = "connecting";
          changes["message"] = "Vitality หมด -> กำลังเปลี่ยนบัญชี Harvest...";
          changes["cycles"] = total_cycles;
          status.update(changes);
        }
        if (!login_bot->start_account_switch(std::nullopt, "harvest_vitality")) {
          log.info("bot.harvest", "ไม่พบบัญชี Harvest ถัดไป -> จบการเก็บเกี่ยว");
          break;
        }
        std::string switch_error;
        if (!login_bot->task_login([&paths]() { return stop_requested(paths); },
                                   &switch_error)) {
          if (stop_requested(paths)) break;
          throw std::runtime_error(
              "สลับบัญชี Harvest ไม่สำเร็จ: " +
              (switch_error.empty() ? std::string("unknown error") : switch_error));
        }
      }
      final_message = "จบการทำงาน (กดเริ่มเก็บเกี่ยว " + std::to_string(total_cycles) + " ครั้ง)";
      {
        Json changes = Json::object();
        changes["state"] = "stopped";
        changes["message"] = final_message;
        changes["cycles"] = total_cycles;
        status.update(changes);
      }
    }
  } catch (const DeviceError& e) {
    exit_code = 1;
    final_state = "error";
    final_message = "เชื่อมต่อ MuMu ไม่ได้: " + std::string(e.what());
    log.error("bot.harvest", final_message);
  } catch (const HarvestFileNotFound& e) {
    exit_code = 2;
    final_state = "error";
    final_message = e.what();
    log.error("bot.harvest", final_message);
  } catch (const std::exception& e) {
    exit_code = 1;
    final_state = "error";
    final_message = "worker error: " + std::string(e.what());
    log.error("bot.harvest", std::string("harvest worker ล้มเหลว: ") + e.what());
  } catch (...) {
    exit_code = 1;
    final_state = "error";
    final_message = "worker error: unknown exception";
    log.error("bot.harvest", "harvest worker ล้มเหลว");
  }

  // finally: (mirrors worker.py)
  if (bot) {
    try {
      bot->request_stop();
    } catch (...) {
    }
  }
  {
    Json changes = Json::object();
    changes["state"] = final_state;
    changes["message"] = final_message;
    changes["error"] = final_state == "error" ? Json(final_message) : Json(nullptr);
    status.update(changes);
  }
  status.stop();
  remove_pid(paths.pid_file(), current_pid);
  return exit_code;
}

}  // namespace hail_hydra
