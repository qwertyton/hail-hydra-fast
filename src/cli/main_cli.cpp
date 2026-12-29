// hail-hydra.exe — CLI entry point (port of bot.py).
#include "bot/engine.h"
#include "cli/bench.h"
#include "cli/roi_picker.h"
#include "core/accounts.h"
#include "core/config.h"
#include "core/imgio.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "core/paths.h"
#include "core/screenshots.h"
#include "core/state.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "core/version.h"
#include "device/device_error.h"
#include "device/mumu_device.h"
#include "harvest/pick.h"
#include "harvest/worker.h"
#include "vision/vision.h"

#include <windows.h>

#include <opencv2/core/utility.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

struct UsageError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct CliError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// ------------------------------------------------------------------ strings

int utf8_len(const std::string& s) {
  int n = 0;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) i += 1;
    else if ((c >> 5) == 0x6) i += 2;
    else if ((c >> 4) == 0xE) i += 3;
    else if ((c >> 3) == 0x1E) i += 4;
    else i += 1;
    ++n;
  }
  return n;
}

std::string utf8_prefix(const std::string& s, int max_cp) {
  int n = 0;
  for (size_t i = 0; i < s.size();) {
    if (n >= max_cp) return s.substr(0, i);
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) i += 1;
    else if ((c >> 5) == 0x6) i += 2;
    else if ((c >> 4) == 0xE) i += 3;
    else if ((c >> 3) == 0x1E) i += 4;
    else i += 1;
    ++n;
  }
  return s;
}

std::string pad_right(const std::string& s, int width) {
  const int len = utf8_len(s);
  if (len >= width) return s;
  return s + std::string(static_cast<size_t>(width - len), ' ');
}

std::string pad_left(const std::string& s, int width) {
  const int len = utf8_len(s);
  if (len >= width) return s;
  return std::string(static_cast<size_t>(width - len), ' ') + s;
}

// Python str(float): integral floats keep ".0".
std::string py_float_str(double v) {
  if (std::isnan(v)) return "nan";
  if (std::isinf(v)) return v > 0 ? "inf" : "-inf";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.15g", v);
  std::string s = buf;
  if (s.find('.') == std::string::npos && s.find('e') == std::string::npos &&
      s.find('E') == std::string::npos) {
    s += ".0";
  }
  return s;
}

std::string format_fixed(double v, int decimals) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  return buf;
}

std::string json_py_str(const Json& v) {
  if (v.is_null()) return "None";
  if (v.is_boolean()) return v.get<bool>() ? "True" : "False";
  if (v.is_string()) return v.get<std::string>();
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number_unsigned()) return std::to_string(v.get<unsigned long long>());
  if (v.is_number_float()) return py_float_str(v.get<double>());
  return v.dump();
}

std::string json_py_repr(const Json& v) {
  if (v.is_null()) return "None";
  if (v.is_boolean()) return v.get<bool>() ? "True" : "False";
  if (v.is_string()) {
    std::string out = "'";
    for (char c : v.get<std::string>()) {
      if (c == '\\') out += "\\\\";
      else if (c == '\'') out += "\\'";
      else if (c == '\n') out += "\\n";
      else if (c == '\r') out += "\\r";
      else out.push_back(c);
    }
    out.push_back('\'');
    return out;
  }
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number_unsigned()) return std::to_string(v.get<unsigned long long>());
  if (v.is_number_float()) return py_float_str(v.get<double>());
  if (v.is_array()) {
    std::string out = "[";
    bool first = true;
    for (const auto& item : v) {
      if (!first) out += ", ";
      first = false;
      out += json_py_repr(item);
    }
    out += "]";
    return out;
  }
  return v.dump();
}

// ------------------------------------------------------------------ parsing

int parse_int_arg(const std::string& text, const std::string& opt_name) {
  try {
    size_t idx = 0;
    const int value = std::stoi(text, &idx);
    if (idx != text.size()) throw std::invalid_argument("trailing");
    return value;
  } catch (...) {
    throw UsageError("argument " + opt_name + ": invalid int value: '" + text + "'");
  }
}

double parse_double_arg(const std::string& text, const std::string& opt_name) {
  try {
    size_t idx = 0;
    const double value = std::stod(text, &idx);
    if (idx != text.size()) throw std::invalid_argument("trailing");
    return value;
  } catch (...) {
    throw UsageError("argument " + opt_name + ": invalid float value: '" + text + "'");
  }
}

std::vector<int> parse_int_list_text(const std::string& text, const char* error_message) {
  std::string normalized = text;
  std::replace(normalized.begin(), normalized.end(), ',', ' ');
  std::istringstream iss(normalized);
  std::vector<std::string> parts;
  std::string tok;
  while (iss >> tok) parts.push_back(tok);
  if (parts.size() != 4) throw CliError(error_message);
  std::vector<int> values;
  for (const auto& p : parts) {
    try {
      size_t idx = 0;
      const double d = std::stod(p, &idx);
      if (idx != p.size()) throw std::invalid_argument("trailing");
      values.push_back(static_cast<int>(d));
    } catch (...) {
      throw CliError(error_message);
    }
  }
  return values;
}

std::optional<Vision::Region> parse_region(const std::optional<std::string>& text) {
  if (!text || text->empty()) return std::nullopt;
  const auto v = parse_int_list_text(
      *text, "--region ต้องเป็น x1 y1 x2 y2 เช่น --region 0 0 960 540");
  return Vision::Region{v[0], v[1], v[2], v[3]};
}

RoiRect parse_roi(const std::string& text) {
  const auto v = parse_int_list_text(
      text, "--roi ต้องเป็น x y w h (มุมซ้ายบน + ความกว้าง + ความสูง)");
  return RoiRect{v[0], v[1], v[2], v[3]};
}

struct ParsedArgs {
  std::map<std::string, std::string> values;
  std::set<std::string> flags;
  std::vector<std::string> positionals;
};

ParsedArgs parse_tokens(const std::vector<std::string>& tokens,
                        const std::set<std::string>& value_options,
                        const std::set<std::string>& flag_options,
                        bool allow_common) {
  ParsedArgs out;
  for (size_t i = 0; i < tokens.size(); ++i) {
    const std::string& tok = tokens[i];
    if (tok == "-h" || tok == "--help") {
      out.flags.insert("help");
      continue;
    }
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
      const bool is_common =
          allow_common && (name == "--instance" || name == "--port" || name == "--wait");
      if (is_common || value_options.count(name) != 0) {
        if (has_inline) {
          out.values[name] = inline_value;
        } else {
          if (i + 1 >= tokens.size()) {
            throw UsageError("argument " + name + ": expected one argument");
          }
          out.values[name] = tokens[++i];
        }
      } else if (flag_options.count(name) != 0) {
        if (has_inline) throw UsageError("argument " + name + ": ignored explicit argument");
        out.flags.insert(name);
      } else {
        throw UsageError("unrecognized arguments: " + tok);
      }
    } else if (tok.size() > 1 && tok[0] == '-' &&
               !(std::isdigit(static_cast<unsigned char>(tok[1])) || tok[1] == '.')) {
      throw UsageError("unrecognized arguments: " + tok);
    } else {
      out.positionals.push_back(tok);
    }
  }
  return out;
}

struct CommonOptions {
  std::optional<int> instance;
  std::optional<int> port;
  double wait = 15.0;
  bool help = false;
};

CommonOptions common_from(const ParsedArgs& parsed, const std::map<std::string, std::string>& pre) {
  CommonOptions out;
  auto get = [&](const std::string& key) -> std::optional<std::string> {
    auto it = parsed.values.find(key);
    if (it != parsed.values.end()) return it->second;
    auto pit = pre.find(key);
    if (pit != pre.end()) return pit->second;
    return std::nullopt;
  };
  if (auto v = get("--instance")) out.instance = parse_int_arg(*v, "--instance");
  if (auto v = get("--port")) out.port = parse_int_arg(*v, "--port");
  if (auto v = get("--wait")) out.wait = parse_double_arg(*v, "--wait");
  out.help = parsed.flags.count("help") != 0;
  return out;
}

Config make_cfg(const CommonOptions& common) {
  Config cfg = Config::load();
  if (common.instance) cfg.instance = *common.instance;
  if (common.port) cfg.adb_port = *common.port;
  return cfg;
}

// ------------------------------------------------------------------ images

cv::Mat load_image_file(const fs::path& path) {
  auto img = imread_unicode(path, cv::IMREAD_COLOR);
  if (!img) throw CliError("เปิดไฟล์ภาพไม่ได้: " + path_to_utf8(path));
  return *img;
}

void save_image_file(const fs::path& path, const cv::Mat& img) {
  if (!imwrite_unicode(path, img)) {
    throw CliError("encode ภาพไม่สำเร็จ: " + path_to_utf8(path));
  }
}

std::string py_suffix_check_name(const std::string& name) {
  // Python: if not Path(name).suffix: name += ".png"
  const fs::path p = path_from_utf8(name);
  const std::string filename = path_to_utf8(p.filename());
  const size_t dot = filename.rfind('.');
  // pathlib treats ".hidden" as having no suffix and trailing "." as no suffix
  const bool has_suffix = dot != std::string::npos && dot != 0 && dot + 1 < filename.size();
  return has_suffix ? name : name + ".png";
}

fs::path resolve_output_path(const std::string& name, const fs::path& default_dir) {
  const fs::path p = path_from_utf8(name);
  if (p.is_absolute()) return p;
  return default_dir / p;
}

// ------------------------------------------------------------------ commands

struct CommandContext {
  std::string command;
  std::map<std::string, std::string> pre_common;
  std::vector<std::string> tokens;
};

void print_top_help() {
  std::printf(
      "usage: hail-hydra [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n"
      "                  คำสั่ง ...\n"
      "\n"
      "บอท Ragnarok: The New World บน MuMu Player (ADB + image recognition)\n"
      "\n"
      "positional arguments:\n"
      "  คำสั่ง\n"
      "    info               ดูข้อมูล MuMu instance, ADB และ templates\n"
      "    launch             เปิด MuMu instance แล้วรอจนพร้อม\n"
      "    shot               แคปหน้าจอบันทึกไปที่โฟลเดอร์ screenshots/\n"
      "    tap                แตะหน้าจอที่พิกัด x y\n"
      "    swipe              ปัดหน้าจอจาก (x1,y1) ไป (x2,y2)\n"
      "    key                กดปุ่ม เช่น back, home, enter\n"
      "    apps               ดูขนาดจอ หน้าจอปัจจุบัน และแอปที่ติดตั้ง\n"
      "    start              เปิดเกมตาม package ใน config\n"
      "    pick               เลือกพื้นที่บนภาพเพื่อบันทึกเป็น template\n"
      "    find               ทดสอบค้นหา template บนหน้าจอ/ภาพ\n"
      "    accounts           ตรวจสอบรายชื่อบัญชีใน accounts.txt / accounts.json\n"
      "    state              ดู state ล่าสุดของบอท (state.json)\n"
      "    reset-state        รีเซ็ต state ทั้งหมด (ลบ state.json)\n"
      "                       ให้เริ่มใหม่ที่บัญชีแรก — หยุดบอทก่อนใช้\n"
      "    clean              ลบภาพเก่าใน screenshots/ (ตามจำนวน/อายุที่กำหนด)\n"
      "    switch             สลับไปบัญชีถัดไปใน accounts.txt (เปิดเกมใหม่ -> กรอก\n"
      "                       id/pass -> ล็อกอิน -> เข้าตัวละคร)\n"
      "    run                เริ่มบอท (Ctrl+C เพื่อหยุด)\n"
      "    harvest-worker     รัน harvest worker (โหมดเก็บเกี่ยว)\n"
      "    harvest-pick       แคป/ครอป template ของโหมด Harvest\n"
      "    bench              วัดประสิทธิภาพ (dev-only: ADB, vision, OCR)\n"
      "\n"
      "options:\n"
      "  -h, --help           show this help message and exit\n"
      "  --instance INSTANCE  เลข MuMu instance (ค่าเริ่มต้นจาก config.json)\n"
      "  --port PORT          ระบุ ADB port เอง (ปกติหาให้อัตโนมัติ)\n"
      "  --wait WAIT          รอเชื่อม ADB กี่วินาที (ค่าเริ่มต้น 15)\n");
}

void print_command_help(const std::string& cmd) {
  if (cmd == "info") std::printf("usage: hail-hydra info [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n\nดูข้อมูล MuMu instance, ADB และ templates\n");
  else if (cmd == "launch") std::printf("usage: hail-hydra launch [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                              [--timeout TIMEOUT]\n\nเปิด MuMu instance แล้วรอจนพร้อม\n\noptions:\n  --timeout TIMEOUT  รอ emulator บูตกี่วินาที (ค่าเริ่มต้น 180)\n");
  else if (cmd == "shot") std::printf("usage: hail-hydra shot [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                            [--name NAME]\n\nแคปหน้าจอบันทึกไปที่โฟลเดอร์ screenshots/\n\noptions:\n  --name NAME        ชื่อไฟล์ (ไม่ต้องใส่ก็ได้)\n");
  else if (cmd == "tap") std::printf("usage: hail-hydra tap [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT] x y\n\nแตะหน้าจอที่พิกัด x y\n");
  else if (cmd == "swipe") std::printf("usage: hail-hydra swipe [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                              [--ms MS] x1 y1 x2 y2\n\nปัดหน้าจอจาก (x1,y1) ไป (x2,y2)\n\noptions:\n  --ms MS            ใช้เวลาปัดกี่มิลลิวินาที (ค่าเริ่มต้น 300)\n");
  else if (cmd == "key") std::printf("usage: hail-hydra key [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT] key\n\nกดปุ่ม เช่น back, home, enter\n");
  else if (cmd == "apps") std::printf("usage: hail-hydra apps [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n\nดูขนาดจอ หน้าจอปัจจุบัน และแอปที่ติดตั้ง\n");
  else if (cmd == "start") std::printf("usage: hail-hydra start [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                              [--package PACKAGE]\n\nเปิดเกมตาม package ใน config\n\noptions:\n  --package PACKAGE  ระบุ package เอง\n");
  else if (cmd == "pick") std::printf("usage: hail-hydra pick [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                             [--source SOURCE] [--roi ROI]\n                             name\n\nเลือกพื้นที่บนภาพเพื่อบันทึกเป็น template\n\npositional arguments:\n  name                 ชื่อ template เช่น popup_close\n\noptions:\n  --source SOURCE      ใช้ภาพจากไฟล์แทนการแคปสด\n  --roi ROI            ระบุ x y w h เอง (ไม่ต้องเปิดหน้าต่างเลือก)\n");
  else if (cmd == "find") std::printf("usage: hail-hydra find [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                             [--source SOURCE] [--threshold THRESHOLD]\n                             [--region REGION] [--all] [--max MAX] [--out OUT]\n                             template\n\nทดสอบค้นหา template บนหน้าจอ/ภาพ\n\npositional arguments:\n  template              ชื่อ template หรือ path ไปยังไฟล์ภาพ\n\noptions:\n  --source SOURCE       ค้นหาในไฟล์ภาพแทนการแคปสด\n  --threshold THRESHOLD\n                        ค่าความเหมือนขั้นต่ำ (0-1)\n  --region REGION       จำกัดพื้นที่ค้นหา: x1 y1 x2 y2\n  --all                 หาทุกตำแหน่งที่เจอ\n  --max MAX             จำนวนสูงสุดเมื่อใช้ --all\n  --out OUT             path ไฟล์ภาพ debug\n");
  else if (cmd == "accounts") std::printf("usage: hail-hydra accounts [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                                 [--file FILE]\n\nตรวจสอบรายชื่อบัญชีใน accounts.txt / accounts.json\n\noptions:\n  --file FILE        path ของไฟล์บัญชี (ค่าเริ่มต้น accounts.txt แล้วจึง accounts.json)\n");
  else if (cmd == "state") std::printf("usage: hail-hydra state [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n\nดู state ล่าสุดของบอท (state.json)\n");
  else if (cmd == "reset-state") std::printf("usage: hail-hydra reset-state [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n\nรีเซ็ต state ทั้งหมด (ลบ state.json) ให้เริ่มใหม่ที่บัญชีแรก — หยุดบอทก่อนใช้\n");
  else if (cmd == "clean") std::printf("usage: hail-hydra clean [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                               [--max MAX] [--days DAYS]\n\nลบภาพเก่าใน screenshots/ (ตามจำนวน/อายุที่กำหนด)\n\noptions:\n  --max MAX          เก็บภาพใหม่สุดไม่เกินกี่ไฟล์ (ค่าเริ่มต้นจาก config: 200)\n  --days DAYS        ลบภาพที่เก่ากว่ากี่วัน (0 = ไม่จำกัดอายุ)\n");
  else if (cmd == "switch") std::printf("usage: hail-hydra switch [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                                [--index INDEX] [--cycles CYCLES]\n\nสลับไปบัญชีถัดไปใน accounts.txt\n\noptions:\n  --index INDEX      index ใน accounts.txt ที่ต้องการสลับไป (เริ่มที่ 0)\n  --cycles CYCLES    วนบอทต่อหลังล็อกอินกี่รอบ (0 = ไม่จำกัด)\n");
  else if (cmd == "run") std::printf("usage: hail-hydra run [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n                             [--task TASK] [--cycles CYCLES]\n\nเริ่มบอท (Ctrl+C เพื่อหยุด)\n\noptions:\n  --task TASK        ชื่องาน: quest = เดินเควสออโต้ (ค่าเริ่มต้น; รองรับเฉพาะ quest)\n  --cycles CYCLES    วนกี่รอบ (0 = ไม่จำกัด)\n");
  else if (cmd == "harvest-worker") std::printf("usage: hail-hydra harvest-worker [-h] [--instance INSTANCE] [--adb-port ADB_PORT]\n                                 [--item ITEM] [--max-cycles MAX_CYCLES]\n                                 [--continuous] [--config CONFIG] [--dry-run]\n\nHail Hydra — Harvest worker (separate process)\n");
  else if (cmd == "harvest-pick") std::printf("usage: hail-hydra harvest-pick [-h] [--instance INSTANCE] [--source SOURCE]\n                               [--roi ROI] name\n\nแคป/ครอป template ของโหมด Harvest\n");
  else if (cmd == "bench") std::printf("usage: hail-hydra bench [-h] [--runs N] [--json] [--source PATH]\n                            [--serial SERIAL]\n\nPhase 6 microbenchmarks (dev-only): ADB transport, vision, OCR\n\noptions:\n  --runs N        จำนวนรอบ (ค่าเริ่มต้น 30)\n  --json          พิมพ์ผลเป็น JSON\n  --source PATH   ภาพหน้าจอสำหรับ benchmark vision\n  --serial SERIAL ADB serial ของอุปกรณ์\n");
}

ParsedArgs parse_command(const CommandContext& ctx, const std::set<std::string>& value_opts,
                         const std::set<std::string>& flag_opts) {
  return parse_tokens(ctx.tokens, value_opts, flag_opts, true);
}

const std::string& require_positional(const ParsedArgs& parsed, size_t index,
                                      const std::string& what) {
  if (index >= parsed.positionals.size()) {
    throw UsageError("the following arguments are required: " + what);
  }
  return parsed.positionals[index];
}

void ensure_positional_count(const ParsedArgs& parsed, size_t expected, const std::string& what) {
  if (parsed.positionals.size() < expected) {
    throw UsageError("the following arguments are required: " + what);
  }
  if (parsed.positionals.size() > expected) {
    std::string extra;
    for (size_t i = expected; i < parsed.positionals.size(); ++i) {
      if (!extra.empty()) extra += " ";
      extra += parsed.positionals[i];
    }
    throw UsageError("unrecognized arguments: " + extra);
  }
}

int cmd_info(const CommandContext& ctx) {
  CommonOptions common = common_from(parse_command(ctx, {}, {}), ctx.pre_common);
  if (common.help) { print_command_help("info"); return 0; }
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);

  std::printf("โฟลเดอร์ MuMu : %s\n", path_to_utf8(cfg.mumu_path()).c_str());
  std::printf("adb.exe        : %s\n", path_to_utf8(cfg.adb_path()).c_str());
  std::printf("MuMuManager    : %s\n", path_to_utf8(cfg.manager_path()).c_str());

  std::printf("\nInstance ของ MuMu:\n");
  std::printf("  %s  %s %s %s %s\n", pad_left("#", 2).c_str(), pad_right("ชื่อ", 20).c_str(),
              pad_right("กำลังรัน", 9).c_str(), pad_right("บูตแล้ว", 9).c_str(),
              pad_right("adb_port", 9).c_str());
  std::vector<Json> rows;
  try {
    rows = dev.all_instances();
  } catch (const DeviceError& e) {
    std::printf("  ⚠️ อ่านรายชื่อ instance ไม่ได้: %s\n", e.what());
  }
  for (const auto& v : rows) {
    auto get = [&](const char* key) -> Json {
      if (!v.is_object()) return nullptr;
      auto it = v.find(key);
      return it == v.end() ? Json(nullptr) : *it;
    };
    int index = -1;
    const Json idx = get("index");
    if (idx.is_number()) index = static_cast<int>(idx.get<double>());
    else if (idx.is_string()) { try { index = std::stoi(idx.get<std::string>()); } catch (...) {} }
    const std::string name = utf8_prefix(json_py_str(get("name")), 20);
    const std::string started = json_py_str(get("is_process_started"));
    const std::string android_started = json_py_str(get("is_android_started"));
    const Json port_val = get("adb_port");
    bool port_truthy = false;
    if (port_val.is_number()) port_truthy = port_val.get<double>() != 0.0;
    else if (port_val.is_string()) port_truthy = !port_val.get<std::string>().empty();
    else if (port_val.is_boolean()) port_truthy = port_val.get<bool>();
    const std::string port_text = port_truthy ? json_py_str(port_val) : "-";
    const std::string mark = index == cfg.instance ? "  <-- เลือก" : "";
    std::printf("  %s  %s %s %s %s%s\n", pad_left(std::to_string(index), 2).c_str(),
                pad_right(name, 20).c_str(), pad_right(started, 9).c_str(),
                pad_right(android_started, 9).c_str(), pad_right(port_text, 9).c_str(),
                mark.c_str());
  }

  std::vector<std::pair<std::string, std::string>> devices;
  try {
    devices = dev.adb_devices();
  } catch (const DeviceError&) {
  }
  std::string devices_text;
  for (const auto& [name, state] : devices) {
    if (!devices_text.empty()) devices_text += ", ";
    devices_text += name + " (" + state + ")";
  }
  if (devices_text.empty()) devices_text = "(ไม่มี)";
  std::printf("\nADB devices ที่เชื่อมอยู่: %s\n", devices_text.c_str());

  Vision vision(cfg.templates_path(), cfg.match_threshold, cfg.match_threads);
  const auto names = vision.template_names();
  std::string names_text;
  for (const auto& n : names) {
    if (!names_text.empty()) names_text += ", ";
    names_text += n;
  }
  if (names_text.empty()) names_text = "(ยังไม่มี — สร้างด้วย: python bot.py pick <ชื่อ>)";
  std::printf("\nconfig: instance=%d, package=%s, threshold=%s, หน่วง=%s-%ss\n", cfg.instance,
              cfg.package.c_str(), py_float_str(cfg.match_threshold).c_str(),
              py_float_str(cfg.delay_min).c_str(), py_float_str(cfg.delay_max).c_str());
  std::printf("templates (%zu): %s\n", names.size(), names_text.c_str());
  return 0;
}

int cmd_launch(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--timeout"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("launch"); return 0; }
  ensure_positional_count(parsed, 0, "");
  double timeout = 180.0;
  if (auto it = parsed.values.find("--timeout"); it != parsed.values.end()) {
    timeout = parse_double_arg(it->second, "--timeout");
  }
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  std::printf("กำลังเปิด MuMu instance %d ...\n", cfg.instance);
  std::fflush(stdout);
  dev.launch(true, timeout);
  std::printf("พร้อมใช้งาน: ADB %s\n", dev.serial() ? dev.serial()->c_str() : "");
  return 0;
}

int cmd_shot(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--name"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("shot"); return 0; }
  ensure_positional_count(parsed, 0, "");
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  cv::Mat img = dev.screenshot();
  std::string name;
  if (auto it = parsed.values.find("--name"); it != parsed.values.end()) name = it->second;
  if (name.empty()) name = local_time_string("%Y%m%d_%H%M%S");
  name = py_suffix_check_name(name);
  const fs::path path =
      path_from_utf8(name).is_absolute() ? path_from_utf8(name) : resolve_output_path(name, cfg.screenshots_path());
  save_image_file(path, img);
  std::printf("บันทึกภาพขนาด %dx%d -> %s\n", img.cols, img.rows, path_to_utf8(path).c_str());
  prune_screenshots(cfg, nullptr);
  return 0;
}

int cmd_tap(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("tap"); return 0; }
  ensure_positional_count(parsed, 2, "x y");
  const int x = parse_int_arg(parsed.positionals[0], "x");
  const int y = parse_int_arg(parsed.positionals[1], "y");
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  dev.tap(x, y);
  std::printf("แตะ (%d, %d)\n", x, y);
  return 0;
}

int cmd_swipe(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--ms"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("swipe"); return 0; }
  ensure_positional_count(parsed, 4, "x1 y1 x2 y2");
  const int x1 = parse_int_arg(parsed.positionals[0], "x1");
  const int y1 = parse_int_arg(parsed.positionals[1], "y1");
  const int x2 = parse_int_arg(parsed.positionals[2], "x2");
  const int y2 = parse_int_arg(parsed.positionals[3], "y2");
  int ms = 300;
  if (auto it = parsed.values.find("--ms"); it != parsed.values.end()) {
    ms = parse_int_arg(it->second, "--ms");
  }
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  dev.swipe(x1, y1, x2, y2, ms);
  std::printf("ปัด (%d, %d) -> (%d, %d) ใน %d ms\n", x1, y1, x2, y2, ms);
  return 0;
}

int cmd_key(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("key"); return 0; }
  ensure_positional_count(parsed, 1, "key");
  const std::string key = parsed.positionals[0];
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  dev.key(key);
  std::printf("กดปุ่ม %s\n", key.c_str());
  return 0;
}

int cmd_apps(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("apps"); return 0; }
  ensure_positional_count(parsed, 0, "");
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  try {
    const auto [w, h] = dev.display_size();
    std::printf("ขนาดจอปัจจุบัน: %dx%d\n", w, h);
  } catch (const DeviceError& e) {
    std::printf("ขนาดจอ: อ่านไม่ได้ (%s)\n", e.what());
  }
  const std::string focus = dev.current_focus();
  std::printf("หน้าจอปัจจุบัน: %s\n", focus.empty() ? "-" : focus.c_str());
  std::printf("แอปที่ติดตั้ง (third-party):\n");
  const auto pkgs = dev.list_packages(true);
  if (pkgs.empty()) {
    std::printf("  (ไม่มี)\n");
  }
  for (const auto& p : pkgs) {
    std::printf("  %s%s\n", p.c_str(), p == cfg.package ? "  <-- package ใน config" : "");
  }
  return 0;
}

int cmd_start(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--package"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("start"); return 0; }
  ensure_positional_count(parsed, 0, "");
  Config cfg = make_cfg(common);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  std::string pkg = cfg.package;
  if (auto it = parsed.values.find("--package"); it != parsed.values.end()) pkg = it->second;
  dev.start_app(pkg);
  std::printf("สั่งเปิดแอป %s แล้ว\n", pkg.c_str());
  return 0;
}

int cmd_pick(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--source", "--roi"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("pick"); return 0; }
  ensure_positional_count(parsed, 1, "name");
  const std::string name = parsed.positionals[0];
  Config cfg = make_cfg(common);

  cv::Mat img;
  if (auto it = parsed.values.find("--source"); it != parsed.values.end()) {
    img = load_image_file(path_from_utf8(it->second));
  } else {
    MumuDevice dev(cfg);
    dev.connect(common.wait);
    img = dev.screenshot();
  }

  RoiRect roi;
  if (auto it = parsed.values.find("--roi"); it != parsed.values.end()) {
    roi = parse_roi(it->second);
  } else {
    std::string picker_error;
    auto picked = pick_roi_interactive(img, &picker_error);
    if (!picked) {
      if (!picker_error.empty()) throw CliError(picker_error);
      std::printf("ยกเลิกการเลือก\n");
      return 1;
    }
    roi = *picked;
  }
  if (roi.w <= 2 || roi.h <= 2) {
    std::printf("ยกเลิกการเลือก\n");
    return 1;
  }
  const int iw = img.cols;
  const int ih = img.rows;
  const int x = std::max(0, std::min(roi.x, iw - 1));
  const int y = std::max(0, std::min(roi.y, ih - 1));
  const int w = std::min(roi.w, iw - x);
  const int h = std::min(roi.h, ih - y);
  const cv::Mat crop = img(cv::Rect(x, y, w, h)).clone();

  std::string out_name = py_suffix_check_name(name);
  fs::path out = path_from_utf8(out_name);
  if (!out.is_absolute()) out = cfg.templates_path() / out;
  save_image_file(out, crop);
  std::printf("บันทึก template '%s' ขนาด %dx%d -> %s\n", path_to_utf8(out.filename()).c_str(), w,
              h, path_to_utf8(out).c_str());
  std::printf("  ตำแหน่งบนจอ: x=%d y=%d กึ่งกลาง (%d, %d)\n", x, y, x + w / 2, y + h / 2);
  return 0;
}

int cmd_find(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--source", "--threshold", "--region", "--max", "--out"},
                                    {"--all"});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("find"); return 0; }
  ensure_positional_count(parsed, 1, "template");
  const std::string tpl_name = parsed.positionals[0];
  Config cfg = make_cfg(common);
  Vision vision(cfg.templates_path(), cfg.match_threshold, cfg.match_threads);
  std::optional<std::string> region_text;
  if (auto it = parsed.values.find("--region"); it != parsed.values.end()) region_text = it->second;
  const auto region = parse_region(region_text);

  cv::Mat img;
  if (auto it = parsed.values.find("--source"); it != parsed.values.end()) {
    img = load_image_file(path_from_utf8(it->second));
  } else {
    MumuDevice dev(cfg);
    dev.connect(common.wait);
    img = dev.screenshot();
  }

  if (!vision.exists(tpl_name)) {
    std::printf("❌ ไม่พบ template '%s' ใน %s\n", tpl_name.c_str(),
                path_to_utf8(cfg.templates_path()).c_str());
    std::printf("   สร้างก่อนด้วย: python bot.py pick %s\n", tpl_name.c_str());
    return 1;
  }
  std::optional<double> threshold_override;
  if (auto it = parsed.values.find("--threshold"); it != parsed.values.end()) {
    threshold_override = parse_double_arg(it->second, "--threshold");
  }
  const double thr = vision.threshold_for(tpl_name, threshold_override);
  const bool all = parsed.flags.count("--all") != 0;
  int limit = 20;
  if (auto it = parsed.values.find("--max"); it != parsed.values.end()) {
    limit = parse_int_arg(it->second, "--max");
  }

  std::optional<Match> best;
  std::vector<Match> matches;
  if (all) {
    matches = vision.find_all(img, tpl_name, thr, region, limit);
    best = vision.find(img, tpl_name, 0.0, region);
  } else {
    best = vision.find(img, tpl_name, 0.0, region);
    if (best && best->score >= thr) matches.push_back(*best);
  }
  if (matches.empty()) {
    std::string score_txt = "ไม่พบ template ในภาพ";
    if (best) score_txt = "คะแนนสูงสุด " + format_fixed(best->score, 3);
    std::printf("ไม่พบ '%s' (%s, threshold %s)\n", tpl_name.c_str(), score_txt.c_str(),
                format_fixed(thr, 2).c_str());
    return 1;
  }
  for (const auto& m : matches) {
    const auto c = m.center();
    std::printf("พบ '%s' คะแนน %s ที่ x=%d y=%d ขนาด %dx%d กึ่งกลาง (%d, %d)\n", m.name.c_str(),
                format_fixed(m.score, 3).c_str(), m.x, m.y, m.w, m.h, c.first, c.second);
  }
  fs::path out;
  if (auto it = parsed.values.find("--out"); it != parsed.values.end()) {
    out = path_from_utf8(it->second);
  } else {
    const std::string stem = path_to_utf8(path_from_utf8(tpl_name).stem());
    out = cfg.screenshots_path() / path_from_utf8("debug_" + stem + ".png");
  }
  save_image_file(out, Vision::annotate(img, matches));
  std::printf("ภาพตรวจสอบ -> %s\n", path_to_utf8(out).c_str());
  prune_screenshots(cfg, nullptr);
  return 0;
}

int cmd_accounts(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--file"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("accounts"); return 0; }
  ensure_positional_count(parsed, 0, "");
  fs::path explicit_path;
  if (auto it = parsed.values.find("--file"); it != parsed.values.end()) {
    explicit_path = path_from_utf8(it->second);
  }
  const fs::path path = resolve_accounts_path(explicit_path);
  const auto accounts = load_accounts(path);

  fs::path shown = path;
  std::error_code ec;
  const fs::path abs_path = fs::absolute(path, ec).lexically_normal();
  const fs::path abs_root = fs::absolute(app_root(), ec).lexically_normal();
  const fs::path rel = abs_path.lexically_relative(abs_root);
  const std::string rel_text = path_to_utf8(rel);
  if (!rel.empty() && rel_text.rfind("..", 0) != 0 && !rel.is_absolute()) shown = rel;

  std::printf("ไฟล์บัญชี: %s (%zu บัญชี)\n", path_to_utf8(shown).c_str(), accounts.size());
  int i = 0;
  for (const auto& a : accounts) {
    ++i;
    const std::string note = a.note.empty() ? "" : "  note=" + a.note;
    std::printf("  %d. %s id=%s  pass=%s%s\n", i, pad_right(a.name, 24).c_str(), a.id.c_str(),
                mask_secret(a.password).c_str(), note.c_str());
  }
  std::printf(
      "\n⚠️ ไฟล์นี้เก็บรหัสผ่านแบบ plaintext — ห้ามแชร์หรืออัปขึ้น git (ถูกกันไว้ใน .gitignore "
      "แล้ว)\n");
  return 0;
}

int cmd_state(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("state"); return 0; }
  ensure_positional_count(parsed, 0, "");
  const Json st = load_state();
  std::error_code ec;
  if (!fs::exists(state_path(), ec)) {
    std::printf("ยังไม่มีไฟล์ state (%s) — จะใช้ค่าเริ่มต้นเมื่อเริ่มบอท\n",
                path_to_utf8(state_path()).c_str());
  } else {
    std::printf("ไฟล์ state: %s\n", path_to_utf8(state_path()).c_str());
  }
  for (auto it = st.begin(); it != st.end(); ++it) {
    const std::string value =
        it.value().is_string() ? it.value().get<std::string>() : json_py_repr(it.value());
    std::printf("  %s: %s\n", it.key().c_str(), value.c_str());
  }
  return 0;
}

int cmd_reset_state(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("reset-state"); return 0; }
  ensure_positional_count(parsed, 0, "");
  std::error_code ec;
  if (fs::exists(state_path(), ec)) {
    fs::remove(state_path(), ec);
    std::printf("รีเซ็ต state แล้ว (ลบ %s)\n", path_to_utf8(state_path()).c_str());
  } else {
    std::printf("ไม่มีไฟล์ state อยู่แล้ว (%s) — ใช้ค่าเริ่มต้นอยู่\n",
                path_to_utf8(state_path()).c_str());
  }
  std::printf("ครั้งต่อไปบอทจะเริ่มที่บัญชีแรก (id 1 ใน accounts.txt)\n");
  return 0;
}

int cmd_clean(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--max", "--days"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("clean"); return 0; }
  ensure_positional_count(parsed, 0, "");
  Config cfg = make_cfg(common);
  if (auto it = parsed.values.find("--max"); it != parsed.values.end()) {
    cfg.screenshots_max_files = parse_int_arg(it->second, "--max");
  }
  if (auto it = parsed.values.find("--days"); it != parsed.values.end()) {
    cfg.screenshots_max_age_days = parse_int_arg(it->second, "--days");
  }
  const int removed = prune_screenshots(cfg, nullptr);
  const fs::path folder = cfg.screenshots_path();
  const auto stats = screenshot_folder_stats(folder);
  std::printf("เหลือ %d ไฟล์ (%s MB) ใน %s (ลบไป %d ไฟล์)\n", stats.count,
              format_fixed(stats.total_mb, 1).c_str(), path_to_utf8(folder).c_str(), removed);
  return 0;
}

std::atomic<RagnarokBot*> g_active_bot{nullptr};
std::atomic<bool> g_console_interrupted{false};

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
  if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT) {
    g_console_interrupted.store(true);
    RagnarokBot* bot = g_active_bot.load();
    if (bot != nullptr) bot->request_stop();
    return TRUE;
  }
  return FALSE;
}

struct ConsoleCtrlGuard {
  explicit ConsoleCtrlGuard(RagnarokBot* bot) {
    g_console_interrupted.store(false);
    g_active_bot.store(bot);
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
  }
  ~ConsoleCtrlGuard() {
    SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
    g_active_bot.store(nullptr);
  }
  ConsoleCtrlGuard(const ConsoleCtrlGuard&) = delete;
  ConsoleCtrlGuard& operator=(const ConsoleCtrlGuard&) = delete;
};

void setup_bot_logging(const Config& cfg, Logger& logger) {
  const fs::path log_file = cfg.logs_path() / daily_log_file_name("bot");
  logger.configure_file(log_file, true);
  logger.info("bot", "บันทึก log ลงไฟล์: " + path_to_utf8(log_file));
}

int finish_after_loop(Logger& logger, int normal_exit_code) {
  if (g_console_interrupted.load()) {
    logger.info("bot.automation", "ได้รับ Ctrl+C — กำลังหยุด...");
    std::printf("\nหยุดแล้ว\n");
    return 130;
  }
  return normal_exit_code;
}

int cmd_switch(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--index", "--cycles"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("switch"); return 0; }
  ensure_positional_count(parsed, 0, "");
  std::optional<int> index;
  if (auto it = parsed.values.find("--index"); it != parsed.values.end()) {
    index = parse_int_arg(it->second, "--index");
  }
  int cycles = 0;
  if (auto it = parsed.values.find("--cycles"); it != parsed.values.end()) {
    cycles = parse_int_arg(it->second, "--cycles");
  }
  Config cfg = make_cfg(common);
  Logger logger;
  setup_bot_logging(cfg, logger);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  Vision vision(cfg.templates_path(), cfg.match_threshold, cfg.match_threads);
  RagnarokBot bot(dev, vision, cfg, logger);
  const std::string index_text = index ? std::to_string(*index) : "None";
  logger.info("bot.automation",
              bot_detail::fmt("คำสั่งสลับบัญชี (login list) — target index = %s",
                              index_text.c_str()));
  ConsoleCtrlGuard guard(&bot);
  if (!bot.start_account_switch(index, "manual")) return 1;
  bot.run_loop("quest", cycles != 0 ? std::optional<int>(cycles) : std::nullopt);
  return finish_after_loop(logger, 0);
}

int cmd_run(const CommandContext& ctx) {
  ParsedArgs parsed = parse_command(ctx, {"--task", "--cycles"}, {});
  CommonOptions common = common_from(parsed, ctx.pre_common);
  if (common.help) { print_command_help("run"); return 0; }
  ensure_positional_count(parsed, 0, "");
  std::string task = "quest";
  if (auto it = parsed.values.find("--task"); it != parsed.values.end()) {
    task = it->second;
    if (task != "quest") {
      throw UsageError("argument --task: invalid choice: '" + task + "' (choose from 'quest')");
    }
  }
  int cycles = 0;
  if (auto it = parsed.values.find("--cycles"); it != parsed.values.end()) {
    cycles = parse_int_arg(it->second, "--cycles");
  }
  Config cfg = make_cfg(common);
  Logger logger;
  setup_bot_logging(cfg, logger);
  prune_screenshots(cfg, &logger);
  MumuDevice dev(cfg);
  dev.connect(common.wait);
  Vision vision(cfg.templates_path(), cfg.match_threshold, cfg.match_threads);
  const auto names = vision.template_names();
  std::string size = "?";
  try {
    const auto [w, h] = dev.display_size();
    size = std::to_string(w) + "x" + std::to_string(h);
  } catch (const DeviceError&) {
    size = "?";
  }
  std::string names_text;
  for (const auto& n : names) {
    if (!names_text.empty()) names_text += ", ";
    names_text += n;
  }
  if (names_text.empty()) names_text = "(ยังไม่มี)";
  const std::string serial = dev.serial() ? *dev.serial() : "None";
  logger.info("bot.automation",
              bot_detail::fmt("เชื่อมต่อ ADB %s | จอ %s | templates: %s", serial.c_str(),
                              size.c_str(), names_text.c_str()));
  if (names.empty()) {
    logger.warning("bot.automation",
                   "ยังไม่มี template — บอทจะแคปจอวนไปเรื่อย ๆ ยังไม่คลิกอะไร (สร้าง templates ก่อน)");
  }
  RagnarokBot bot(dev, vision, cfg, logger);
  ConsoleCtrlGuard guard(&bot);
  bot.run_loop(task, cycles != 0 ? std::optional<int>(cycles) : std::nullopt);
  return finish_after_loop(logger, 0);
}

int cmd_harvest_worker(const CommandContext& ctx) {
  std::vector<std::string> args;
  if (auto it = ctx.pre_common.find("--instance"); it != ctx.pre_common.end()) {
    args.push_back("--instance");
    args.push_back(it->second);
  }
  if (auto it = ctx.pre_common.find("--port"); it != ctx.pre_common.end()) {
    args.push_back("--adb-port");
    args.push_back(it->second);
  }
  args.insert(args.end(), ctx.tokens.begin(), ctx.tokens.end());
  return worker_main(args);
}

int cmd_harvest_pick(const CommandContext& ctx) {
  std::vector<std::string> args;
  if (auto it = ctx.pre_common.find("--instance"); it != ctx.pre_common.end()) {
    args.push_back("--instance");
    args.push_back(it->second);
  }
  args.insert(args.end(), ctx.tokens.begin(), ctx.tokens.end());
  return harvest_pick_main(args);
}

int run_cli(int argc, char** argv) {
  std::vector<std::string> tokens;
  for (int i = 1; i < argc; ++i) tokens.emplace_back(argv[i]);
  if (tokens.empty()) {
    print_top_help();
    return 2;
  }

  CommandContext ctx;
  size_t i = 0;
  for (; i < tokens.size(); ++i) {
    const std::string& tok = tokens[i];
    if (tok == "-h" || tok == "--help") {
      print_top_help();
      return 0;
    }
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
      if (name == "--instance" || name == "--port" || name == "--wait") {
        if (has_inline) {
          ctx.pre_common[name] = inline_value;
        } else {
          if (i + 1 >= tokens.size()) throw UsageError("argument " + name + ": expected one argument");
          ctx.pre_common[name] = tokens[++i];
        }
        continue;
      }
      throw UsageError("unrecognized arguments: " + tok);
    }
    ctx.command = tok;
    ++i;
    break;
  }
  if (ctx.command.empty()) {
    throw UsageError("the following arguments are required: คำสั่ง");
  }
  ctx.tokens.assign(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.end());

  const std::set<std::string> commands = {
      "info", "launch", "shot", "tap", "swipe", "key", "apps", "start", "pick",
      "find", "accounts", "state", "reset-state", "clean", "switch", "run", "harvest-worker",
      "harvest-pick", "bench"};
  if (commands.count(ctx.command) == 0) {
    throw UsageError("argument คำสั่ง: invalid choice: '" + ctx.command + "'");
  }

  const std::string& cmd = ctx.command;
  if (cmd == "info") return cmd_info(ctx);
  if (cmd == "launch") return cmd_launch(ctx);
  if (cmd == "shot") return cmd_shot(ctx);
  if (cmd == "tap") return cmd_tap(ctx);
  if (cmd == "swipe") return cmd_swipe(ctx);
  if (cmd == "key") return cmd_key(ctx);
  if (cmd == "apps") return cmd_apps(ctx);
  if (cmd == "start") return cmd_start(ctx);
  if (cmd == "pick") return cmd_pick(ctx);
  if (cmd == "find") return cmd_find(ctx);
  if (cmd == "accounts") return cmd_accounts(ctx);
  if (cmd == "state") return cmd_state(ctx);
  if (cmd == "reset-state") return cmd_reset_state(ctx);
  if (cmd == "clean") return cmd_clean(ctx);
  if (cmd == "switch") return cmd_switch(ctx);
  if (cmd == "run") return cmd_run(ctx);
  if (cmd == "harvest-worker") return cmd_harvest_worker(ctx);
  if (cmd == "harvest-pick") return cmd_harvest_pick(ctx);
  if (cmd == "bench") return bench_main(ctx.tokens);
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  // Keep OpenCV internal parallel_for serial; Vision's match_threads controls
  // the per-process worker budget (important when running several instances).
  cv::setNumThreads(1);
  try {
    return run_cli(argc, argv);
  } catch (const UsageError& e) {
    std::printf("usage: hail-hydra [-h] [--instance INSTANCE] [--port PORT] [--wait WAIT]\n"
                "                  คำสั่ง ...\n");
    std::fprintf(stderr, "hail-hydra: error: %s\n", e.what());
    return 2;
  } catch (const DeviceError& e) {
    std::fprintf(stderr, "❌ %s\n", e.what());
    return 1;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "❌ %s\n", e.what());
    return 1;
  }
}
