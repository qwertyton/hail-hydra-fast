#include "harvest/settings.h"

#include "core/utf8.h"
#include "harvest/items.h"
#include "harvest/paths.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace hail_hydra {

namespace {

bool py_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array()) return !v.empty();
  if (v.is_object()) return !v.empty();
  return true;
}

std::string strip_py_ws(const std::string& s) {
  const char* ws = " \t\r\n\v\f";
  const size_t first = s.find_first_not_of(ws);
  if (first == std::string::npos) return {};
  const size_t last = s.find_last_not_of(ws);
  return s.substr(first, last - first + 1);
}

std::optional<long long> py_int(const Json& v) {
  if (v.is_boolean()) return v.get<bool>() ? 1LL : 0LL;
  if (v.is_number_integer()) return v.get<long long>();
  if (v.is_number_unsigned()) {
    const unsigned long long u = v.get<unsigned long long>();
    if (u > static_cast<unsigned long long>(std::numeric_limits<long long>::max())) {
      return std::numeric_limits<long long>::max();
    }
    return static_cast<long long>(u);
  }
  if (v.is_number_float()) {
    const double d = v.get<double>();
    if (!std::isfinite(d)) return std::nullopt;
    return static_cast<long long>(std::trunc(d));
  }
  if (v.is_string()) {
    std::string s = strip_py_ws(v.get<std::string>());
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
        return neg ? std::numeric_limits<long long>::min()
                   : std::numeric_limits<long long>::max();
      }
      value = value * 10 + digit;
    }
    if (!any) return std::nullopt;
    return neg ? -value : value;
  }
  return std::nullopt;
}

std::optional<double> py_float(const Json& v) {
  if (v.is_boolean()) return v.get<bool>() ? 1.0 : 0.0;
  if (v.is_number()) return v.get<double>();
  if (v.is_string()) {
    std::string s = strip_py_ws(v.get<std::string>());
    if (s.empty()) return std::nullopt;
    std::string cleaned;
    cleaned.reserve(s.size());
    for (char c : s) {
      if (c != '_') cleaned.push_back(c);
    }
    errno = 0;
    char* end = nullptr;
    const double d = std::strtod(cleaned.c_str(), &end);
    if (end == cleaned.c_str() || *end != '\0') return std::nullopt;
    return d;
  }
  return std::nullopt;
}

std::string py_str(const Json& v) {
  if (v.is_null()) return "None";
  if (v.is_boolean()) return v.get<bool>() ? "True" : "False";
  if (v.is_string()) return v.get<std::string>();
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number_unsigned()) return std::to_string(v.get<unsigned long long>());
  if (v.is_number_float()) return v.dump();
  return v.dump();
}

int clamp_to_int(long long value) {
  if (value > std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
  if (value < std::numeric_limits<int>::min()) return std::numeric_limits<int>::min();
  return static_cast<int>(value);
}

}  // namespace

Json default_nav_templates() {
  Json nav = Json::object();
  nav["menu_open"] = "nav/menu_open";
  nav["life_jobs"] = "nav/life_jobs";
  Json tab = Json::object();
  tab["collect"] = "nav/tab_collect";
  tab["fishing"] = "nav/tab_fishing";
  tab["mining"] = "nav/tab_mining";
  nav["tab"] = std::move(tab);
  Json start = Json::object();
  start["collect"] = "nav/start_collect";
  start["fishing"] = "nav/start_fishing";
  start["mining"] = "nav/start_mining";
  nav["start"] = std::move(start);
  nav["gather_prompt"] = "nav/gather_prompt";
  nav["confirm"] = "nav/confirm_gather";
  return nav;
}

Json HarvestConfig::to_json() const {
  Json j = Json::object();
  j["instance"] = instance;
  if (adb_port) {
    j["adb_port"] = *adb_port;
  } else {
    j["adb_port"] = nullptr;
  }
  if (selected_item) {
    j["selected_item"] = *selected_item;
  } else {
    j["selected_item"] = nullptr;
  }
  j["continuous"] = continuous;
  j["max_cycles"] = max_cycles;
  j["detect_interval"] = detect_interval;
  j["start_cooldown"] = start_cooldown;
  j["item_tap_delay"] = item_tap_delay;
  j["nav_delay"] = nav_delay;
  j["confirm_delay"] = confirm_delay;
  j["nav_templates"] = nav_templates;
  j["stop_templates"] = stop_templates;
  return j;
}

HarvestConfig HarvestConfig::from_json(const Json& data) {
  HarvestConfig cfg;
  if (!data.is_object()) return cfg;

  auto it = data.find("instance");
  if (it != data.end() && !it->is_null()) {
    if (auto v = py_int(*it)) cfg.instance = std::max(0, clamp_to_int(*v));
  }

  it = data.find("adb_port");
  if (it != data.end()) {
    if (it->is_null()) {
      cfg.adb_port = std::nullopt;
    } else if (auto v = py_int(*it)) {
      cfg.adb_port = clamp_to_int(*v);
    } else {
      cfg.adb_port = std::nullopt;
    }
  }

  it = data.find("selected_item");
  if (it != data.end()) {
    if (py_truthy(*it)) {
      cfg.selected_item = py_str(*it);
    } else {
      cfg.selected_item = std::nullopt;
    }
  }

  it = data.find("continuous");
  if (it != data.end()) {
    cfg.continuous = py_truthy(*it);
  }

  it = data.find("max_cycles");
  if (it != data.end() && !it->is_null()) {
    if (auto v = py_int(*it)) {
      if (*v < 1) *v = 1;
      cfg.max_cycles = clamp_to_int(*v);
    }
  }

  for (const char* key : {"detect_interval", "start_cooldown", "item_tap_delay", "nav_delay",
                          "confirm_delay"}) {
    it = data.find(key);
    if (it == data.end() || it->is_null()) continue;
    if (auto v = py_float(*it)) {
      const double value = std::max(0.0, *v);
      if (std::string(key) == "detect_interval") cfg.detect_interval = value;
      else if (std::string(key) == "start_cooldown") cfg.start_cooldown = value;
      else if (std::string(key) == "item_tap_delay") cfg.item_tap_delay = value;
      else if (std::string(key) == "nav_delay") cfg.nav_delay = value;
      else if (std::string(key) == "confirm_delay") cfg.confirm_delay = value;
    }
  }

  it = data.find("nav_templates");
  if (it != data.end() && it->is_object()) {
    Json merged = default_nav_templates();
    for (auto nit = it->begin(); nit != it->end(); ++nit) {
      const std::string key = nit.key();
      const Json& value = nit.value();
      if ((key == "tab" || key == "start") && value.is_object() && merged.contains(key) &&
          merged[key].is_object()) {
        for (auto sub = value.begin(); sub != value.end(); ++sub) {
          merged[key][sub.key()] = py_str(sub.value());
        }
      } else if (!value.is_null()) {
        merged[key] = py_str(value);
      }
    }
    cfg.nav_templates = std::move(merged);
  }

  it = data.find("stop_templates");
  if (it != data.end() && it->is_array()) {
    std::vector<std::string> stops;
    for (const auto& entry : *it) {
      const std::string text = py_str(entry);
      if (!strip_py_ws(text).empty()) stops.push_back(text);
    }
    cfg.stop_templates = std::move(stops);
  }

  return cfg;
}

HarvestConfig load_config(const std::filesystem::path& path) {
  const std::filesystem::path p = path.empty() ? default_paths().config() : path;
  try {
    const std::string text = read_text_file(p);
    auto parsed = try_parse_json(text);
    if (!parsed) return HarvestConfig();
    return HarvestConfig::from_json(*parsed);
  } catch (...) {
    return HarvestConfig();
  }
}

std::filesystem::path save_config(const HarvestConfig& cfg, const std::filesystem::path& path) {
  const std::filesystem::path p = path.empty() ? default_paths().config() : path;
  const std::string content = json_dump_pretty(cfg.to_json());
  write_bytes_atomic(p, content, ".harvest_cfg_");
  return p;
}

std::optional<std::string> nav_template_name(const HarvestConfig& cfg, const std::string& kind,
                                             const std::optional<std::string>& category) {
  const Json& nav = cfg.nav_templates;
  if (!nav.is_object()) return std::nullopt;
  if (kind == "tab" || kind == "start") {
    auto tit = nav.find(kind);
    if (tit == nav.end() || !tit->is_object() || !category) return std::nullopt;
    auto vit = tit->find(*category);
    if (vit == tit->end()) return std::nullopt;
    if (!py_truthy(*vit)) return std::nullopt;
    return py_str(*vit);
  }
  auto vit = nav.find(kind);
  if (vit == nav.end()) return std::nullopt;
  if (!py_truthy(*vit)) return std::nullopt;
  return py_str(*vit);
}

std::optional<std::string> item_template_name(const HarvestConfig& cfg) {
  const HarvestItem* item = get_item(cfg.selected_item);
  if (item == nullptr) return std::nullopt;
  return item->template_name;
}

std::pair<bool, std::string> require_valid_selection(const HarvestConfig& cfg) {
  const HarvestItem* item = get_item(cfg.selected_item);
  if (item == nullptr) return {false, "ยังไม่ได้เลือกไอเทมในแท็บ Harvest"};
  if (harvest_category_by_key(item->category) == nullptr) {
    return {false, "หมวดของไอเทมไม่ถูกต้อง: " + item->category};
  }
  return {true, ""};
}

std::vector<std::string> required_templates(const HarvestConfig& cfg) {
  const auto item_tpl = item_template_name(cfg);
  const HarvestItem* item = get_item(cfg.selected_item);
  if (!item_tpl || item_tpl->empty() || item == nullptr) return {};
  std::vector<std::string> names{*item_tpl};
  if (auto start_tpl = nav_template_name(cfg, "start", item->category)) {
    names.push_back(*start_tpl);
  }
  return names;
}

std::vector<std::string> optional_templates(const HarvestConfig& cfg) {
  const HarvestItem* item = get_item(cfg.selected_item);
  if (item == nullptr) return {};
  std::vector<std::string> names;
  for (const char* kind : {"menu_open", "life_jobs", "gather_prompt", "confirm"}) {
    if (auto name = nav_template_name(cfg, kind)) names.push_back(*name);
  }
  if (auto tab_tpl = nav_template_name(cfg, "tab", item->category)) names.push_back(*tab_tpl);
  return names;
}

namespace {

bool template_exists(const std::filesystem::path& templates_dir, const std::string& name) {
  std::error_code ec;
  const std::filesystem::path p = path_from_utf8(name);
  if (p.is_absolute() && std::filesystem::is_regular_file(p, ec)) return true;
  const std::filesystem::path base = templates_dir / p;
  if (std::filesystem::is_regular_file(base, ec)) return true;
  for (const char* ext : {".png", ".jpg", ".jpeg", ".bmp"}) {
    const std::filesystem::path cand = path_from_utf8(path_to_utf8(base) + ext);
    if (std::filesystem::is_regular_file(cand, ec)) return true;
  }
  return false;
}

}  // namespace

std::vector<std::string> missing_templates(const HarvestConfig& cfg,
                                           const std::filesystem::path& templates_dir,
                                           bool include_optional) {
  std::vector<std::string> names = required_templates(cfg);
  if (include_optional) {
    for (const auto& name : optional_templates(cfg)) names.push_back(name);
  }
  std::vector<std::string> missing;
  for (const auto& name : names) {
    if (!template_exists(templates_dir, name)) missing.push_back(name);
  }
  return missing;
}

}  // namespace hail_hydra
