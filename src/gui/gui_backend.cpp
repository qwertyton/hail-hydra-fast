#include "gui/gui_core.h"

#include "bot/engine.h"
#include "core/config.h"
#include "core/screenshots.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "device/device_error.h"
#include "device/mumu_device.h"
#include "gui/settings_form.h"
#include "vision/vision.h"

#include <windows.h>

#include <opencv2/imgcodecs.hpp>

#include <cstdio>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace hail_hydra {
namespace gui {

namespace {

class RealBotControl final : public IBotControl {
 public:
  explicit RealBotControl(RagnarokBot& bot) : bot_(bot) {}
  bool start_account_switch(int target_index, const std::string& reason) override {
    return bot_.start_account_switch(target_index, reason);
  }
  void run_loop(const std::string& task, std::optional<int> max_cycles) override {
    bot_.run_loop(task, max_cycles);
  }
  void request_stop() override { bot_.request_stop(); }

 private:
  RagnarokBot& bot_;
};

class RealBotBackend final : public BotRunBackend {
 public:
  void run(const Config& cfg, const std::string& task, std::optional<int> max_cycles,
           std::optional<int> switch_index, Logger& logger,
           const BotCallbacks& callbacks) override {
    callbacks.set_phase("กำลังเชื่อมต่อ MuMu/ADB ...");
    prune_screenshots(cfg, &logger);
    MumuDevice dev(cfg);
    dev.connect(15.0);
    if (callbacks.cancel_requested()) {
      logger.info("bot.gui", "ยกเลิกก่อนเริ่มบอท");
      return;
    }
    Vision vision(cfg.templates_path(), cfg.match_threshold, cfg.match_threads);
    RagnarokBot bot(dev, vision, cfg, logger);
    auto control = std::make_shared<RealBotControl>(bot);
    callbacks.set_active_bot(control);
    struct ActiveGuard {
      const BotCallbacks& callbacks;
      ~ActiveGuard() { callbacks.set_active_bot(nullptr); }
    } guard{callbacks};

    std::string size = "?";
    try {
      const auto wh = dev.display_size();
      size = std::to_string(wh.first) + "x" + std::to_string(wh.second);
    } catch (const DeviceError&) {
      size = "?";
    }
    const std::string serial = dev.serial() ? *dev.serial() : "None";
    logger.info("bot.gui", bot_detail::fmt("เชื่อมต่อแล้ว: ADB %s | จอ %s | templates: %d",
                                           serial.c_str(), size.c_str(),
                                           static_cast<int>(vision.template_names().size())));
    if (switch_index) {
      callbacks.set_phase("กำลังสลับบัญชี ...");
      if (!bot.start_account_switch(*switch_index, "manual")) {
        logger.info("bot.gui", "ไม่สามารถเริ่มสลับบัญชีได้ (ดูข้อความด้านบน)");
        return;
      }
      if (callbacks.cancel_requested()) return;
      callbacks.set_phase("กำลังทำงาน: สลับบัญชี + quest");
      bot.run_loop("quest", std::nullopt);
    } else {
      callbacks.set_phase("กำลังทำงาน: " + task);
      bot.run_loop(task, max_cycles);
    }
  }
};

Json json_field_or_null(const Json& obj, const char* key) {
  if (obj.is_object()) {
    auto it = obj.find(key);
    if (it != obj.end()) return *it;
  }
  return Json(nullptr);
}

bool json_truthy_value(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

int json_index_value(const Json& obj) {
  const Json v = json_field_or_null(obj, "index");
  if (v.is_number_integer()) return static_cast<int>(v.get<long long>());
  if (v.is_number_unsigned()) return static_cast<int>(v.get<unsigned long long>());
  if (v.is_number_float()) return static_cast<int>(v.get<double>());
  if (v.is_string()) {
    const auto parsed = parse_py_int64(v.get<std::string>());
    if (parsed) return static_cast<int>(*parsed);
  }
  return -1;
}

void write_binary_file(const std::filesystem::path& path, const std::vector<unsigned char>& bytes) {
  FILE* fh = nullptr;
  if (_wfopen_s(&fh, path.wstring().c_str(), L"wb") != 0 || fh == nullptr) {
    throw std::runtime_error("cannot write " + path_to_utf8(path));
  }
  const size_t written =
      bytes.empty() ? 0 : std::fwrite(bytes.data(), 1, bytes.size(), fh);
  const int close_rc = std::fclose(fh);
  if (written != bytes.size() || close_rc != 0) {
    throw std::runtime_error("cannot write " + path_to_utf8(path));
  }
}

class RealToolBackend final : public ToolBackend {
 public:
  ToolOutcome info(const Config& cfg) override {
    std::vector<std::string> lines;
    lines.push_back("โฟลเดอร์ MuMu : " + path_to_utf8(cfg.mumu_path()));
    try {
      lines.push_back(format_info_label("adb.exe", path_to_utf8(cfg.adb_path())));
    } catch (const std::exception& e) {
      lines.push_back(format_info_label_error("adb.exe", e.what()));
    }
    try {
      lines.push_back(format_info_label("MuMuManager", path_to_utf8(cfg.manager_path())));
    } catch (const std::exception& e) {
      lines.push_back(format_info_label_error("MuMuManager", e.what()));
    }

    MumuDevice dev(cfg);
    std::vector<Json> rows;
    try {
      rows = dev.all_instances();
    } catch (const std::exception& e) {
      rows.clear();
      lines.push_back(std::string("อ่านรายการ MuMu instance ไม่ได้: ") + e.what());
    }
    if (!rows.empty()) {
      lines.push_back("");
      lines.push_back("MuMu instances:");
      for (const auto& v : rows) {
        const std::string mark =
            json_index_value(v) == cfg.instance ? "  <-- ใช้งาน" : "";
        const Json name_v = json_field_or_null(v, "name");
        const std::string name_s =
            name_v.is_null() ? "" : py_str_json(name_v);
        const Json port_v = json_field_or_null(v, "adb_port");
        const std::string port_s = json_truthy_value(port_v) ? py_str_json(port_v) : "-";
        lines.push_back("  #" + py_str_json(json_field_or_null(v, "index")) + " " + name_s +
                        "  started=" + py_str_json(json_field_or_null(v, "is_process_started")) +
                        "  android=" + py_str_json(json_field_or_null(v, "is_android_started")) +
                        "  adb_port=" + port_s + mark);
      }
    }
    try {
      const auto devices = dev.adb_devices();
      std::string joined;
      for (size_t i = 0; i < devices.size(); ++i) {
        if (i != 0) joined += ", ";
        joined += devices[i].first + " (" + devices[i].second + ")";
      }
      if (joined.empty()) joined = "(ไม่พบอุปกรณ์)";
      lines.push_back("");
      lines.push_back("ADB devices: " + joined);
    } catch (const std::exception& e) {
      lines.push_back(std::string("ADB devices: อ่านไม่ได้ (") + e.what() + ")");
    }

    std::vector<std::string> names;
    try {
      Vision vision(cfg.templates_path(), cfg.match_threshold, cfg.match_threads);
      names = vision.template_names();
    } catch (const std::exception& e) {
      names.clear();
      lines.push_back(std::string("อ่าน template ไม่ได้: ") + e.what());
    }
    lines.push_back("");
    lines.push_back("config: instance=" + std::to_string(cfg.instance) +
                    ", package=" + cfg.package + ", server=" + cfg.server_name +
                    ", threshold=" + py_float_str(cfg.match_threshold));
    if (!names.empty()) {
      std::string shown;
      const size_t limit = names.size() < 12 ? names.size() : 12;
      for (size_t i = 0; i < limit; ++i) {
        if (i != 0) shown += ", ";
        shown += names[i];
      }
      if (names.size() > 12) shown += " ...";
      lines.push_back("templates (" + std::to_string(names.size()) + "): " + shown);
    } else {
      lines.push_back("templates (0): ไม่พบไฟล์ template");
    }
    std::string message;
    for (size_t i = 0; i < lines.size(); ++i) {
      if (i != 0) message += "\n";
      message += lines[i];
    }
    ToolOutcome out;
    out.ok = true;
    out.message = message;
    return out;
  }

  ToolOutcome launch(const Config& cfg) override {
    MumuDevice dev(cfg);
    dev.launch(true, 180.0);
    ToolOutcome out;
    out.ok = true;
    out.message = "เปิด MuMu instance " + std::to_string(cfg.instance) + " สำเร็จ (ADB " +
                  (dev.serial() ? *dev.serial() : "None") + ")";
    return out;
  }

  ToolOutcome start_game(const Config& cfg) override {
    MumuDevice dev(cfg);
    dev.connect(15.0);
    dev.start_app(cfg.package);
    ToolOutcome out;
    out.ok = true;
    out.message = "ส่งคำสั่งเปิดเกม " + cfg.package + " แล้ว";
    return out;
  }

  ToolOutcome screenshot(const Config& cfg, Logger& logger) override {
    MumuDevice dev(cfg);
    dev.connect(15.0);
    const cv::Mat img = dev.screenshot();
    const std::string name = local_time_string("%Y%m%d_%H%M%S") + ".png";
    const auto path = cfg.screenshots_path() / path_from_utf8(name);
    std::vector<unsigned char> buf;
    if (!cv::imencode(".png", img, buf)) {
      throw std::runtime_error("encode ภาพหน้าจอไม่สำเร็จ");
    }
    write_binary_file(path, buf);
    prune_screenshots(cfg, &logger);
    ToolOutcome out;
    out.ok = true;
    out.message = "แคปหน้าจอ " + std::to_string(img.cols) + "x" + std::to_string(img.rows) +
                  " -> " + path_to_utf8(path);
    return out;
  }

  PackageScanResult scan_packages(const Config& cfg) override {
    MumuDevice dev(cfg);
    dev.connect(15.0);
    PackageScanResult out;
    out.packages = dev.list_packages(true);
    try {
      out.foreground = dev.foreground_package();
    } catch (const DeviceError&) {
      out.foreground.clear();
    }
    out.ok = true;
    return out;
  }
};

}  // namespace

std::shared_ptr<BotRunBackend> make_real_bot_backend() {
  return std::make_shared<RealBotBackend>();
}

std::shared_ptr<ToolBackend> make_real_tool_backend() {
  return std::make_shared<RealToolBackend>();
}

}  // namespace gui
}  // namespace hail_hydra
