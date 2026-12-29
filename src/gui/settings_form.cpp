#include "gui/settings_form.h"

#include "core/paths.h"
#include "core/utf8.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <system_error>

namespace hail_hydra {
namespace gui {

namespace {

std::string strip_ws_impl(const std::string& s) {
  static const char* ws = " \t\r\n\v\f";
  const size_t first = s.find_first_not_of(ws);
  if (first == std::string::npos) return {};
  const size_t last = s.find_last_not_of(ws);
  return s.substr(first, last - first + 1);
}

std::vector<std::string> split_ws(const std::string& s) {
  std::vector<std::string> out;
  size_t i = 0;
  const char* ws = " \t\r\n\v\f";
  while (i < s.size()) {
    const size_t start = s.find_first_not_of(ws, i);
    if (start == std::string::npos) break;
    const size_t end = s.find_first_of(ws, start);
    if (end == std::string::npos) {
      out.push_back(s.substr(start));
      break;
    }
    out.push_back(s.substr(start, end - start));
    i = end + 1;
  }
  return out;
}

std::vector<std::string> split_char(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t start = 0;
  for (;;) {
    const size_t pos = s.find(sep, start);
    if (pos == std::string::npos) {
      out.push_back(s.substr(start));
      break;
    }
    out.push_back(s.substr(start, pos - start));
    start = pos + 1;
  }
  return out;
}

bool in_int_range(long long v) {
  return v >= std::numeric_limits<int>::min() && v <= std::numeric_limits<int>::max();
}

bool py_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

struct ParsedValue {
  std::string kind;
  std::string str;
  long long integer = 0;
  std::optional<long long> opt_integer;
  double number = 0.0;
  std::array<long long, 2> point{0, 0};
  std::vector<std::string> list;
};

// Port of gui.py _parse_setting(label, kind, raw). Throws SettingsError.
ParsedValue parse_setting(const std::string& label, const std::string& kind,
                          const std::string& raw) {
  ParsedValue out;
  out.kind = kind;
  if (kind == "str") {
    if (raw.empty()) throw SettingsError(label + ": ห้ามเว้นว่าง");
    out.str = raw;
    return out;
  }
  if (kind == "int") {
    auto v = parse_py_int64(raw);
    if (!v) throw SettingsError(label + ": ต้องเป็นจำนวนเต็ม");
    out.integer = *v;
    return out;
  }
  if (kind == "opt_int") {
    if (raw.empty()) {
      out.opt_integer = std::nullopt;
      return out;
    }
    auto v = parse_py_int64(raw);
    if (!v) throw SettingsError(label + ": ต้องเป็นจำนวนเต็ม หรือเว้นว่าง");
    out.opt_integer = *v;
    return out;
  }
  if (kind == "float") {
    auto v = parse_py_float(raw);
    if (!v) throw SettingsError(label + ": ต้องเป็นตัวเลข");
    out.number = *v;
    return out;
  }
  if (kind == "point") {
    std::string replaced = raw;
    std::replace(replaced.begin(), replaced.end(), ',', ' ');
    const auto parts = split_ws(replaced);
    if (parts.size() != 2) {
      throw SettingsError(label + ": ต้องเป็น x, y (เช่น 230, 285)");
    }
    auto x = parse_py_int64(parts[0]);
    auto y = parse_py_int64(parts[1]);
    if (!x || !y) throw SettingsError(label + ": x และ y ต้องเป็นจำนวนเต็ม");
    out.point = {*x, *y};
    return out;
  }
  if (kind == "list") {
    std::string replaced = raw;
    std::replace(replaced.begin(), replaced.end(), '\n', ',');
    for (const auto& part : split_char(replaced, ',')) {
      const std::string trimmed = strip_ws_impl(part);
      if (!trimmed.empty()) out.list.push_back(trimmed);
    }
    if (out.list.empty()) throw SettingsError(label + ": ต้องมีอย่างน้อย 1 ค่า");
    return out;
  }
  throw SettingsError(label + ": ชนิดข้อมูลไม่รู้จัก (" + kind + ")");
}

void throw_too_large(const std::string& label) {
  // C++ Config uses 32-bit ints where Python uses unbounded ints.
  throw SettingsError(label + ": ค่าเกินขอบเขตที่รองรับ");
}

// Port of gui.py _RANGE_CHECKS. Returns empty string when valid.
std::string check_range(const std::string& key, const std::string& label, const ParsedValue& v) {
  auto fail = [&](const char* msg) { return label + ": " + msg; };
  if (key == "instance") {
    if (!(v.integer >= 0)) return fail("ต้องเป็น 0 หรือมากกว่า");
  } else if (key == "adb_port") {
    if (v.opt_integer && !(*v.opt_integer >= 1 && *v.opt_integer <= 65535)) {
      return fail("ต้องอยู่ระหว่าง 1-65535 (หรือเว้นว่าง)");
    }
  } else if (key == "match_threshold") {
    if (!(v.number > 0 && v.number <= 1)) return fail("ต้องมากกว่า 0 และไม่เกิน 1");
  } else if (key == "sleep_scale") {
    if (!(v.number >= 0.05 && v.number <= 10)) return fail("ต้องอยู่ระหว่าง 0.05-10");
  } else if (key == "delay_min") {
    if (!(v.number >= 0)) return fail("ต้องไม่ติดลบ");
  } else if (key == "delay_max") {
    if (!(v.number >= 0)) return fail("ต้องไม่ติดลบ");
  } else if (key == "check_interval") {
    if (!(v.number > 0)) return fail("ต้องมากกว่า 0");
  } else if (key == "stuck_timeout") {
    if (!(v.number >= 0)) return fail("ต้องไม่ติดลบ (0 = ปิด)");
  } else if (key == "quest_click_interval") {
    if (!(v.number > 0)) return fail("ต้องมากกว่า 0");
  } else if (key == "screenshots_max_files") {
    if (!(v.integer >= 0)) return fail("ต้องไม่ติดลบ");
  } else if (key == "screenshots_max_age_days") {
    if (!(v.integer >= 0)) return fail("ต้องไม่ติดลบ");
  } else if (key == "adb_transport") {
    if (v.str != "auto" && v.str != "socket" && v.str != "process") {
      return fail("ต้องเป็น auto, socket หรือ process");
    }
  } else if (key == "foreground_cache_ms") {
    if (!(v.integer >= 0)) return fail("ต้องไม่ติดลบ");
  } else if (key == "match_threads") {
    if (!(v.integer >= 0)) return fail("ต้องไม่ติดลบ");
  } else if (key == "ocr_backend") {
    if (v.str != "auto" && v.str != "winrt" && v.str != "powershell") {
      return fail("ต้องเป็น auto, winrt หรือ powershell");
    }
  }
  return {};
}

void assign_field(Config& cfg, const std::string& key, const std::string& label,
                  const ParsedValue& v) {
  auto set_int = [&](int& field) {
    if (!in_int_range(v.integer)) throw_too_large(label);
    field = static_cast<int>(v.integer);
  };
  auto set_point = [&](std::array<int, 2>& field) {
    if (!in_int_range(v.point[0]) || !in_int_range(v.point[1])) throw_too_large(label);
    field = {static_cast<int>(v.point[0]), static_cast<int>(v.point[1])};
  };
  if (key == "mumu_dir") cfg.mumu_dir = v.str;
  else if (key == "instance") set_int(cfg.instance);
  else if (key == "adb_port") {
    if (v.opt_integer) {
      if (!in_int_range(*v.opt_integer)) throw_too_large(label);
      cfg.adb_port = static_cast<int>(*v.opt_integer);
    } else {
      cfg.adb_port = std::nullopt;
    }
  } else if (key == "package") cfg.package = v.str;
  else if (key == "server_name") cfg.server_name = v.str;
  else if (key == "server_tabs") cfg.server_tabs = v.list;
  else if (key == "templates_dir") cfg.templates_dir = v.str;
  else if (key == "screenshots_dir") cfg.screenshots_dir = v.str;
  else if (key == "logs_dir") cfg.logs_dir = v.str;
  else if (key == "match_threshold") cfg.match_threshold = v.number;
  else if (key == "delay_min") cfg.delay_min = v.number;
  else if (key == "delay_max") cfg.delay_max = v.number;
  else if (key == "sleep_scale") cfg.sleep_scale = v.number;
  else if (key == "check_interval") cfg.check_interval = v.number;
  else if (key == "stuck_timeout") cfg.stuck_timeout = v.number;
  else if (key == "quest_click_point") set_point(cfg.quest_click_point);
  else if (key == "quest_click_interval") cfg.quest_click_interval = v.number;
  else if (key == "dialogue_skip_point") set_point(cfg.dialogue_skip_point);
  else if (key == "screenshots_max_files") set_int(cfg.screenshots_max_files);
  else if (key == "screenshots_max_age_days") set_int(cfg.screenshots_max_age_days);
  else if (key == "adb_transport") cfg.adb_transport = v.str;
  else if (key == "foreground_cache_ms") set_int(cfg.foreground_cache_ms);
  else if (key == "match_threads") set_int(cfg.match_threads);
  else if (key == "ocr_backend") cfg.ocr_backend = v.str;
}

}  // namespace

// ------------------------------------------------------------------ basic helpers

std::string strip_ws(const std::string& s) { return strip_ws_impl(s); }

std::optional<long long> parse_py_int64(const std::string& raw) {
  const std::string s = strip_ws_impl(raw);
  if (s.empty()) return std::nullopt;
  size_t i = 0;
  bool neg = false;
  if (s[i] == '+' || s[i] == '-') {
    neg = s[i] == '-';
    ++i;
  }
  if (i >= s.size()) return std::nullopt;
  unsigned long long acc = 0;
  bool any = false;
  bool prev_underscore = false;
  for (; i < s.size(); ++i) {
    const char c = s[i];
    if (c == '_') {
      if (!any || prev_underscore || i + 1 >= s.size()) return std::nullopt;
      prev_underscore = true;
      continue;
    }
    if (c < '0' || c > '9') return std::nullopt;
    prev_underscore = false;
    any = true;
    const unsigned digit = static_cast<unsigned>(c - '0');
    if (acc > (static_cast<unsigned long long>(std::numeric_limits<long long>::max()) - digit) / 10) {
      return std::nullopt;
    }
    acc = acc * 10 + digit;
  }
  if (!any || prev_underscore) return std::nullopt;
  const long long value = static_cast<long long>(acc);
  return neg ? -value : value;
}

std::optional<double> parse_py_float(const std::string& raw) {
  const std::string s = strip_ws_impl(raw);
  if (s.empty()) return std::nullopt;
  std::string cleaned;
  cleaned.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (c == 'x' || c == 'X') return std::nullopt;  // Python float() rejects hex floats
    if (c == '_') {
      if (i == 0 || i + 1 >= s.size()) return std::nullopt;
      const char prev = s[i - 1];
      const char next = s[i + 1];
      const bool prev_digit = prev >= '0' && prev <= '9';
      const bool next_digit = next >= '0' && next <= '9';
      if (!prev_digit || !next_digit) return std::nullopt;
      continue;
    }
    cleaned.push_back(c);
  }
  errno = 0;
  char* end = nullptr;
  const double value = std::strtod(cleaned.c_str(), &end);
  if (end == cleaned.c_str() || *end != '\0') return std::nullopt;
  return value;
}

std::string py_float_str(double value) {
  char buf[64];
  const auto res = std::to_chars(buf, buf + sizeof(buf), value);
  std::string s;
  if (res.ec == std::errc()) {
    s.assign(buf, res.ptr);
  } else {
    std::snprintf(buf, sizeof(buf), "%.17g", value);
    s = buf;
  }
  if (s.find_first_of(".eEni") == std::string::npos) s += ".0";
  return s;
}

std::string py_str_json(const Json& value) {
  if (value.is_null()) return "None";
  if (value.is_boolean()) return value.get<bool>() ? "True" : "False";
  if (value.is_string()) return value.get<std::string>();
  if (value.is_number_integer()) return std::to_string(value.get<long long>());
  if (value.is_number_unsigned()) return std::to_string(value.get<unsigned long long>());
  if (value.is_number_float()) return py_float_str(value.get<double>());
  return value.dump();
}

// ------------------------------------------------------------------ settings spec

const std::vector<SettingSpec>& settings_spec() {
  static const std::vector<SettingSpec> spec = {
      {"mumu_dir", "โฟลเดอร์ MuMu", "str", "conn"},
      {"instance", "MuMu instance", "int", "conn"},
      {"adb_port", "ADB port (เว้นว่าง = อัตโนมัติ)", "opt_int", "conn"},
      {"package", "Package เกม", "str", "conn"},
      {"server_name", "ชื่อเซิร์ฟเวอร์", "str", "game"},
      {"server_tabs", "แท็บเซิร์ฟเวอร์ (คั่นด้วย ,)", "list", "game"},
      {"match_threshold", "match_threshold (0-1]", "float", "speed"},
      {"sleep_scale", "sleep_scale (0.05-10)", "float", "speed"},
      {"delay_min", "delay_min (วินาที)", "float", "speed"},
      {"delay_max", "delay_max (วินาที)", "float", "speed"},
      {"check_interval", "check_interval (วินาที)", "float", "speed"},
      {"stuck_timeout", "stuck_timeout (วินาที, 0=ปิด)", "float", "speed"},
      {"quest_click_interval", "quest_click_interval (วินาที)", "float", "adv"},
      {"quest_click_point", "จุดคลิกแผงเควส (x, y)", "point", "adv"},
      {"dialogue_skip_point", "จุดข้ามบทสนทนา (x, y)", "point", "adv"},
      {"screenshots_max_files", "เก็บภาพหน้าจอสูงสุด (ไฟล์)", "int", "adv"},
      {"screenshots_max_age_days", "ลบภาพเก่ากว่า (วัน, 0=ไม่จำกัด)", "int", "adv"},
      // Config keys present in Config but absent from the old Tk form.
      {"templates_dir", "โฟลเดอร์ templates", "str", "paths"},
      {"screenshots_dir", "โฟลเดอร์ screenshots", "str", "paths"},
      {"logs_dir", "โฟลเดอร์ logs", "str", "paths"},
      // SPEC.md section 5 optional keys (Phase 0-5 defaults = legacy behaviour).
      {"adb_transport", "adb_transport (auto/socket/process)", "str", "tuning"},
      {"foreground_cache_ms", "foreground_cache_ms (มิลลิวินาที, 0=ปิด)", "int", "tuning"},
      {"match_threads", "match_threads (0=อัตโนมัติ, 1=ปิดขนาน)", "int", "tuning"},
      {"ocr_backend", "ocr_backend (auto/winrt/powershell)", "str", "tuning"},
  };
  return spec;
}

const SettingSpec* setting_spec_by_key(const std::string& key) {
  for (const auto& row : settings_spec()) {
    if (row.key == key) return &row;
  }
  return nullptr;
}

std::vector<std::string> settings_group_keys(const std::string& group) {
  std::vector<std::string> keys;
  for (const auto& row : settings_spec()) {
    if (row.group == group) keys.push_back(row.key);
  }
  return keys;
}

std::string settings_group_title(const std::string& group) {
  if (group == "conn") return "การเชื่อมต่อ MuMu";
  if (group == "game") return "เกมและเซิร์ฟเวอร์";
  if (group == "paths") return "โฟลเดอร์ไฟล์";
  if (group == "speed") return "ความเร็วและความเสถียร";
  if (group == "adv") return "ขั้นสูง";
  if (group == "tuning") return "ตัวเลือกเสริม";
  return group;
}

std::vector<PackageCandidate> package_scan_candidates(
    const std::vector<std::string>& packages, const std::string& current_package,
    const std::string& foreground_package, const std::string& query) {
  auto lower = [](const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
  };
  const std::string q = lower(strip_ws_impl(query));
  std::vector<PackageCandidate> out;
  out.reserve(packages.size());
  for (const auto& pkg : packages) {
    if (pkg.empty()) continue;
    if (!q.empty() && lower(pkg).find(q) == std::string::npos) continue;
    out.push_back(PackageCandidate{pkg, pkg == current_package, pkg == foreground_package});
  }
  std::sort(out.begin(), out.end(), [](const PackageCandidate& a, const PackageCandidate& b) {
    if (a.is_foreground != b.is_foreground) return a.is_foreground;
    if (a.is_current != b.is_current) return a.is_current;
    return a.name < b.name;
  });
  out.erase(std::unique(out.begin(), out.end(),
                        [](const PackageCandidate& a, const PackageCandidate& b) {
                          return a.name == b.name;
                        }),
            out.end());
  return out;
}

const std::vector<std::string>& settings_left_groups() {
  static const std::vector<std::string> groups = {"conn", "game", "paths"};
  return groups;
}

const std::vector<std::string>& settings_right_groups() {
  static const std::vector<std::string> groups = {"speed", "adv", "tuning"};
  return groups;
}

std::map<std::string, std::string> values_from_config(const Config& cfg) {
  std::map<std::string, std::string> out;
  auto point_text = [](const std::array<int, 2>& p) {
    return std::to_string(p[0]) + ", " + std::to_string(p[1]);
  };
  auto list_text = [](const std::vector<std::string>& items) {
    std::string s;
    for (size_t i = 0; i < items.size(); ++i) {
      if (i != 0) s += ", ";
      s += items[i];
    }
    return s;
  };
  for (const auto& row : settings_spec()) {
    const std::string& key = row.key;
    if (key == "mumu_dir") out[key] = cfg.mumu_dir;
    else if (key == "instance") out[key] = std::to_string(cfg.instance);
    else if (key == "adb_port") out[key] = cfg.adb_port ? std::to_string(*cfg.adb_port) : "";
    else if (key == "package") out[key] = cfg.package;
    else if (key == "server_name") out[key] = cfg.server_name;
    else if (key == "server_tabs") out[key] = list_text(cfg.server_tabs);
    else if (key == "templates_dir") out[key] = cfg.templates_dir;
    else if (key == "screenshots_dir") out[key] = cfg.screenshots_dir;
    else if (key == "logs_dir") out[key] = cfg.logs_dir;
    else if (key == "match_threshold") out[key] = py_float_str(cfg.match_threshold);
    else if (key == "delay_min") out[key] = py_float_str(cfg.delay_min);
    else if (key == "delay_max") out[key] = py_float_str(cfg.delay_max);
    else if (key == "sleep_scale") out[key] = py_float_str(cfg.sleep_scale);
    else if (key == "check_interval") out[key] = py_float_str(cfg.check_interval);
    else if (key == "stuck_timeout") out[key] = py_float_str(cfg.stuck_timeout);
    else if (key == "quest_click_point") out[key] = point_text(cfg.quest_click_point);
    else if (key == "quest_click_interval") out[key] = py_float_str(cfg.quest_click_interval);
    else if (key == "dialogue_skip_point") out[key] = point_text(cfg.dialogue_skip_point);
    else if (key == "screenshots_max_files") out[key] = std::to_string(cfg.screenshots_max_files);
    else if (key == "screenshots_max_age_days") {
      out[key] = std::to_string(cfg.screenshots_max_age_days);
    } else if (key == "adb_transport") out[key] = cfg.adb_transport;
    else if (key == "foreground_cache_ms") out[key] = std::to_string(cfg.foreground_cache_ms);
    else if (key == "match_threads") out[key] = std::to_string(cfg.match_threads);
    else if (key == "ocr_backend") out[key] = cfg.ocr_backend;
  }
  return out;
}

Config settings_from_values(const std::map<std::string, std::string>& values,
                            const Config& base) {
  Config cfg = base;
  for (const auto& row : settings_spec()) {
    auto it = values.find(row.key);
    const std::string raw = strip_ws_impl(it != values.end() ? it->second : std::string());
    ParsedValue parsed = parse_setting(row.label, row.kind, raw);
    const std::string range_error = check_range(row.key, row.label, parsed);
    if (!range_error.empty()) throw SettingsError(range_error);
    assign_field(cfg, row.key, row.label, parsed);
  }
  if (cfg.delay_max < cfg.delay_min) {
    throw SettingsError("delay_max ต้องมากกว่าหรือเท่ากับ delay_min");
  }
  return cfg;
}

// ------------------------------------------------------------------ accounts helpers

AccountEditResult validate_account_edit(const std::optional<Account>& existing,
                                        const std::string& id_raw,
                                        const std::string& password_raw,
                                        const std::string& note_raw) {
  AccountEditResult out;
  const std::string acc_id = strip_ws_impl(id_raw);
  const std::string password = strip_ws_impl(password_raw);
  const std::string note = strip_ws_impl(note_raw);
  if (acc_id.empty()) {
    out.error = "กรุณากรอก ID / อีเมล";
    return out;
  }
  if (password.empty()) {
    out.error = "กรุณากรอกรหัสผ่าน";
    return out;
  }
  if (acc_id.find(',') != std::string::npos || password.find(',') != std::string::npos) {
    out.error = "ID และรหัสผ่านต้องไม่มีเครื่องหมาย ,";
    return out;
  }
  const std::string name =
      (existing && existing->id == acc_id) ? existing->name : std::string(acc_id);
  out.ok = true;
  out.account = Account{name, acc_id, password, note};
  return out;
}

std::string account_status_text(bool done) { return done ? "เสร็จแล้ว" : "ยังไม่เสร็จ"; }

std::vector<std::string> switch_combo_labels(const std::vector<Account>& accounts) {
  std::vector<std::string> out;
  out.reserve(accounts.size());
  for (size_t i = 0; i < accounts.size(); ++i) {
    out.push_back(std::to_string(i + 1) + ". " + accounts[i].id);
  }
  return out;
}

int default_switch_index(const std::vector<Account>& accounts,
                         const std::set<std::string>& done_ids) {
  if (accounts.empty()) return -1;
  for (size_t i = 0; i < accounts.size(); ++i) {
    if (done_ids.count(accounts[i].id) == 0) return static_cast<int>(i);
  }
  return 0;
}

std::string accounts_display_path(const std::filesystem::path& accounts_path) {
  const auto root = app_root();
  std::error_code ec;
  const auto rel = std::filesystem::relative(accounts_path, root, ec);
  if (!ec && !rel.empty()) {
    const std::string rel_text = path_to_utf8(rel);
    if (rel_text.rfind("..", 0) != 0) return rel_text;
  }
  return path_to_utf8(accounts_path);
}

std::string accounts_header_text(const std::filesystem::path& accounts_path, bool file_exists,
                                 size_t count) {
  const std::string shown = accounts_display_path(accounts_path);
  const std::string file_state =
      file_exists ? "มีไฟล์แล้ว" : "ยังไม่มีไฟล์ — กด 'บันทึก' เพื่อสร้าง";
  return "ไฟล์บัญชี: " + shown + " (" + file_state + ") • " + std::to_string(count) + " บัญชี";
}

std::string accounts_dirty_text(bool dirty) {
  return dirty ? "● มีการแก้ไขที่ยังไม่บันทึก" : "";
}

bool all_accounts_are_examples(const std::vector<Account>& accounts) {
  for (const auto& acc : accounts) {
    const std::string id = strip_ws_impl(acc.id);
    bool starts = id.size() >= 5;
    if (starts) {
      const char* prefix = "your_";
      for (size_t i = 0; i < 5; ++i) {
        char c = id[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != prefix[i]) {
          starts = false;
          break;
        }
      }
    }
    if (!starts) return false;
  }
  return true;
}

std::optional<int> parse_run_cycles(const std::string& raw) {
  auto v = parse_py_int64(strip_ws_impl(raw));
  if (!v || *v < 1 || *v > std::numeric_limits<int>::max()) return std::nullopt;
  return static_cast<int>(*v);
}

// ------------------------------------------------------------------ log helpers

LogTag log_tag_for_level(LogLevel level) {
  switch (level) {
    case LogLevel::Error:
      return LogTag::Error;
    case LogLevel::Warning:
      return LogTag::Warning;
    case LogLevel::Debug:
    case LogLevel::Info:
      return LogTag::Info;
  }
  return LogTag::Info;
}

LogTag log_tag_for_message(const std::string& message) {
  if (message.find(" ERROR ") != std::string::npos) return LogTag::Error;
  if (message.find(" WARNING ") != std::string::npos) return LogTag::Warning;
  return LogTag::Info;
}

const char* log_tag_hex(LogTag tag) {
  switch (tag) {
    case LogTag::Error:
      return "#f47067";
    case LogTag::Warning:
      return "#e5c07b";
    case LogTag::Info:
      return "#cfd3d8";
  }
  return "#cfd3d8";
}

DisplayLogLine format_gui_log_line(LogLevel level, const std::string& raw_line) {
  DisplayLogLine out;
  out.tag = log_tag_for_level(level);
  std::string message = raw_line;
  std::string time_part;
  // Core Logger format: "YYYY-MM-DD HH:MM:SS LEVEL name message".
  if (raw_line.size() >= 20 && raw_line[4] == '-' && raw_line[7] == '-' &&
      raw_line[10] == ' ' && raw_line[13] == ':' && raw_line[16] == ':' &&
      raw_line[19] == ' ') {
    time_part = raw_line.substr(11, 8);
    const size_t level_end = raw_line.find(' ', 20);
    if (level_end != std::string::npos) {
      const size_t name_end = raw_line.find(' ', level_end + 1);
      if (name_end != std::string::npos) {
        message = raw_line.substr(name_end + 1);
      } else {
        message.clear();
      }
    }
  }
  if (time_part.empty()) {
    out.text = raw_line;
    return out;
  }
  std::string lvl = log_level_name(level);
  if (lvl.size() < 7) lvl.append(7 - lvl.size(), ' ');
  out.text = time_part + "  " + lvl + "  " + message;
  return out;
}

DisplayLogLine format_log_message_line(const std::string& line) {
  DisplayLogLine out;
  out.tag = log_tag_for_message(line);
  out.text = line;
  return out;
}

// ------------------------------------------------------------------ state text

std::string screen_label(const std::string& screen) {
  static const std::pair<const char*, const char*> labels[] = {
      {"", "—"},
      {"in_game", "อยู่ในเกม"},
      {"switching", "กำลังสลับบัญชี"},
      {"class2_done", "เปลี่ยน Class 2 (Bard) เสร็จแล้ว"},
      {"all_done", "ทำครบทุกบัญชีแล้ว"},
      {"login", "หน้า login"},
      {"login_submitted", "ส่งข้อมูล login แล้ว (รอเข้าเกม)"},
      {"class2_confirm", "ยืนยันการเปลี่ยน Class 2"},
      {"title", "หน้า title"},
      {"char_select", "หน้าเลือกตัวละคร"},
  };
  for (const auto& entry : labels) {
    if (screen == entry.first) return entry.second;
  }
  return screen.empty() ? "—" : screen;
}

std::string current_account_text(int current_index, const std::string& current_id) {
  if (current_index >= 0 && !current_id.empty()) {
    return "#" + std::to_string(current_index + 1) + "  " + current_id;
  }
  return "— (ยังไม่เริ่ม / จะเริ่มบัญชีแรก)";
}

std::string progress_text(size_t done_now, size_t total) {
  if (total == 0) return "— (ยังไม่มีบัญชี)";
  return "ทำเสร็จแล้ว " + std::to_string(done_now) + "/" + std::to_string(total) + " บัญชี";
}

std::string format_elapsed(double seconds) {
  long long s = static_cast<long long>(seconds);
  if (s < 0) s = 0;
  const long long h = s / 3600;
  const long long m = (s % 3600) / 60;
  const long long sec = s % 60;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld", h, m, sec);
  return buf;
}

BadgeStyle bot_status_badge(bool running, bool stopping) {
  if (running) return BadgeStyle{"● กำลังทำงาน", "#1f4229", "#7ee787"};
  if (stopping) return BadgeStyle{"● กำลังหยุด...", "#4a3a18", "#f2cc60"};
  return BadgeStyle{"● หยุดอยู่", "#35383d", "#c9ced6"};
}

BadgeStyle harvest_state_badge(const std::string& state) {
  if (state == "starting") return {"● กำลังเริ่ม", "#4a3a18", "#f2cc60"};
  if (state == "connecting") return {"● กำลังเชื่อมต่อ", "#4a3a18", "#f2cc60"};
  if (state == "running") return {"● กำลังเก็บเกี่ยว", "#1f4229", "#7ee787"};
  if (state == "navigating") return {"● กำลังนำทาง", "#1f4229", "#7ee787"};
  if (state == "selecting") return {"● เลือกไอเทม", "#1f4229", "#7ee787"};
  if (state == "harvesting") return {"● เก็บเกี่ยว", "#1f4229", "#7ee787"};
  if (state == "stopping") return {"● กำลังหยุด...", "#4a3a18", "#f2cc60"};
  if (state == "error") return {"● ผิดพลาด", "#4b2424", "#ff9b95"};
  return {"● หยุดแล้ว", "#35383d", "#c9ced6"};
}

// ------------------------------------------------------------------ assets / logs

std::filesystem::path asset_path(const std::string& filename) {
  std::error_code ec;
  const auto p = app_root() / L"assets" / path_from_utf8(filename);
  if (std::filesystem::is_regular_file(p, ec)) return p;
  return {};
}

std::vector<std::filesystem::path> harvest_icon_candidates(const std::string& rel,
                                                           const std::filesystem::path& root) {
  const auto base = root.empty() ? app_root() : root;
  const auto rel_path = path_from_utf8(rel);
  std::vector<std::filesystem::path> out;
  out.push_back(base / L"assets" / L"harvest" / L"icons" / rel_path);
  out.push_back(base / L"modes" / L"harvest" / L"icons" / rel_path);
  // Fallback to the read-only Python reference assets when running from a
  // dev build without synced assets (SPEC.md 3.8 / task Phase 5).
  out.push_back(std::filesystem::path(LR"(D:\project\hail-hydra\assets\harvest\icons)") / rel_path);
  out.push_back(std::filesystem::path(LR"(D:\project\hail-hydra\modes\harvest\icons)") / rel_path);
  return out;
}

std::filesystem::path harvest_icon_path(const std::string& rel,
                                        const std::filesystem::path& root) {
  std::error_code ec;
  for (const auto& cand : harvest_icon_candidates(rel, root)) {
    if (std::filesystem::is_regular_file(cand, ec)) return cand;
  }
  return {};
}

std::optional<std::filesystem::path> latest_harvest_log(const std::filesystem::path& logs_dir) {
  std::error_code ec;
  if (!std::filesystem::is_directory(logs_dir, ec)) return std::nullopt;
  std::optional<std::filesystem::path> best;
  std::filesystem::file_time_type best_time{};
  for (std::filesystem::directory_iterator it(logs_dir, ec), end; !ec && it != end;
       it.increment(ec)) {
    const std::string name = path_to_utf8(it->path().filename());
    if (name.rfind("harvest_", 0) != 0 || name.size() < 4 ||
        name.compare(name.size() - 4, 4, ".log") != 0) {
      continue;
    }
    std::error_code file_ec;
    if (!it->is_regular_file(file_ec)) continue;
    const auto mtime = it->last_write_time(file_ec);
    if (file_ec) continue;
    if (!best || mtime > best_time) {
      best = it->path();
      best_time = mtime;
    }
  }
  return best;
}

std::vector<std::string> split_log_lines(const std::string& text) {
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

std::vector<std::string> tail_lines(const std::string& text, size_t max_lines) {
  auto lines = split_log_lines(text);
  if (lines.size() > max_lines) {
    lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(max_lines));
  }
  return lines;
}

// ------------------------------------------------------------------ tools helpers

std::string format_info_label(const std::string& label, const std::string& value) {
  std::string padded = label;
  while (padded.size() < 12) padded.push_back(' ');
  return padded + " : " + value;
}

std::string format_info_label_error(const std::string& label, const std::string& error) {
  return format_info_label(label, "ไม่พบ (" + error + ")");
}

CleanScreenshotsResult clean_all_screenshots(const std::filesystem::path& folder) {
  CleanScreenshotsResult out;
  std::error_code ec;
  if (!std::filesystem::is_directory(folder, ec)) return out;
  for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end;
       it.increment(ec)) {
    const std::string name = path_to_utf8(it->path().filename());
    if (name == ".gitkeep") continue;
    std::error_code file_ec;
    if (!it->is_regular_file(file_ec)) continue;
    std::error_code rm_ec;
    if (std::filesystem::remove(it->path(), rm_ec) && !rm_ec) ++out.removed;
  }
  std::error_code count_ec;
  for (std::filesystem::directory_iterator it(folder, count_ec), end; !count_ec && it != end;
       it.increment(count_ec)) {
    const std::string name = path_to_utf8(it->path().filename());
    if (name == ".gitkeep") continue;
    std::error_code file_ec;
    if (it->is_regular_file(file_ec)) ++out.left;
  }
  return out;
}

// ------------------------------------------------------------------ harvest form

HarvestUiFields harvest_ui_fields_from_config(const HarvestConfig& cfg) {
  HarvestUiFields f;
  f.instance = std::to_string(cfg.instance);
  f.adb_port = cfg.adb_port ? std::to_string(*cfg.adb_port) : "";
  f.run_mode = cfg.continuous ? "continuous" : "cycles";
  f.cycles = std::to_string(std::max(1, cfg.max_cycles));
  f.detect_interval = py_float_str(cfg.detect_interval);
  f.start_cooldown = py_float_str(cfg.start_cooldown);
  f.item_tap_delay = py_float_str(cfg.item_tap_delay);
  f.nav_delay = py_float_str(cfg.nav_delay);
  f.confirm_delay = py_float_str(cfg.confirm_delay);
  return f;
}

std::optional<std::string> apply_harvest_ui_fields(HarvestConfig& cfg,
                                                   const HarvestUiFields& fields) {
  auto inst = parse_py_int64(strip_ws_impl(fields.instance));
  if (!inst || *inst < 0 || *inst > std::numeric_limits<int>::max()) {
    return "MuMu instance ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป";
  }
  std::optional<int> port;
  const std::string port_raw = strip_ws_impl(fields.adb_port);
  if (!port_raw.empty()) {
    auto p = parse_py_int64(port_raw);
    if (!p || *p < 1 || *p > 65535) return "ADB port ต้องเป็น 1-65535 หรือเว้นว่าง";
    port = static_cast<int>(*p);
  }
  const bool continuous = fields.run_mode != "cycles";
  int max_cycles = 1;
  if (!continuous) {
    auto c = parse_py_int64(strip_ws_impl(fields.cycles));
    if (!c || *c < 1 || *c > std::numeric_limits<int>::max()) {
      return "จำนวนรอบต้องเป็นตัวเลขตั้งแต่ 1 ขึ้นไป";
    }
    max_cycles = static_cast<int>(*c);
  }
  struct TimingSpec {
    const char* name;
    const std::string* raw;
    double* target;
  };
  TimingSpec timings[] = {
      {"detect_interval", &fields.detect_interval, &cfg.detect_interval},
      {"start_cooldown", &fields.start_cooldown, &cfg.start_cooldown},
      {"item_tap_delay", &fields.item_tap_delay, &cfg.item_tap_delay},
      {"nav_delay", &fields.nav_delay, &cfg.nav_delay},
      {"confirm_delay", &fields.confirm_delay, &cfg.confirm_delay},
  };
  double parsed_timings[5] = {0, 0, 0, 0, 0};
  for (size_t i = 0; i < 5; ++i) {
    auto v = parse_py_float(*timings[i].raw);
    if (!v || !(*v >= 0)) {
      return std::string(timings[i].name) + " ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป";
    }
    parsed_timings[i] = *v;
  }
  cfg.instance = static_cast<int>(*inst);
  cfg.adb_port = port;
  cfg.continuous = continuous;
  cfg.max_cycles = max_cycles;
  for (size_t i = 0; i < 5; ++i) *timings[i].target = parsed_timings[i];
  return std::nullopt;
}

HarvestStatusView harvest_status_view(const Json& status) {
  HarvestStatusView view;
  view.state = "stopped";
  if (!status.is_object()) return view;
  auto sit = status.find("state");
  if (sit != status.end() && py_truthy(*sit)) view.state = py_str_json(*sit);
  auto mit = status.find("message");
  if (mit != status.end() && py_truthy(*mit)) view.message = py_str_json(*mit);
  auto cit = status.find("cycles");
  const bool has_cycles = cit != status.end() && !cit->is_null();
  const bool append_cycles = view.state == "harvesting" || view.state == "stopped" ||
                             view.state == "error";
  if (has_cycles && append_cycles && view.message.find("ครั้ง") == std::string::npos) {
    view.message += "  (กดเริ่มแล้ว " + py_str_json(*cit) + " ครั้ง)";
  }
  if (view.state == "error") {
    auto eit = status.find("error");
    if (eit != status.end() && py_truthy(*eit)) view.message = py_str_json(*eit);
  }
  return view;
}

}  // namespace gui
}  // namespace hail_hydra
