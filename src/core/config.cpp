#include "core/config.h"

#include "core/paths.h"
#include "core/utf8.h"

#include <algorithm>
#include <cmath>
#include <system_error>

namespace hail_hydra {

namespace {

const Json* find_key(const Json& data, const char* key) {
  if (!data.is_object()) return nullptr;
  auto it = data.find(key);
  if (it == data.end()) return nullptr;
  return &(*it);
}

std::string read_string(const Json& data, const char* key, const std::string& def) {
  const Json* v = find_key(data, key);
  if (!v || v->is_null()) return def;
  if (v->is_string()) return v->get<std::string>();
  throw std::runtime_error(std::string("config key '") + key + "' must be a string");
}

int read_int(const Json& data, const char* key, int def) {
  const Json* v = find_key(data, key);
  if (!v || v->is_null()) return def;
  if (v->is_number_integer()) return static_cast<int>(v->get<long long>());
  if (v->is_number_unsigned()) return static_cast<int>(v->get<unsigned long long>());
  if (v->is_number_float()) return static_cast<int>(v->get<double>());
  if (v->is_boolean()) return v->get<bool>() ? 1 : 0;
  throw std::runtime_error(std::string("config key '") + key + "' must be a number");
}

double read_double(const Json& data, const char* key, double def) {
  const Json* v = find_key(data, key);
  if (!v || v->is_null()) return def;
  if (v->is_number()) return v->get<double>();
  throw std::runtime_error(std::string("config key '") + key + "' must be a number");
}

std::optional<int> read_opt_int(const Json& data, const char* key) {
  const Json* v = find_key(data, key);
  if (!v || v->is_null()) return std::nullopt;
  if (v->is_number_integer()) return static_cast<int>(v->get<long long>());
  if (v->is_number_unsigned()) return static_cast<int>(v->get<unsigned long long>());
  if (v->is_number_float()) return static_cast<int>(v->get<double>());
  throw std::runtime_error(std::string("config key '") + key + "' must be a number or null");
}

std::vector<std::string> read_string_list(const Json& data, const char* key,
                                          const std::vector<std::string>& def) {
  const Json* v = find_key(data, key);
  if (!v || v->is_null()) return def;
  if (!v->is_array()) throw std::runtime_error(std::string("config key '") + key + "' must be a list");
  std::vector<std::string> out;
  out.reserve(v->size());
  for (const auto& item : *v) {
    out.push_back(json_to_string(item));
  }
  return out;
}

std::array<int, 2> read_point(const Json& data, const char* key, std::array<int, 2> def) {
  const Json* v = find_key(data, key);
  if (!v || v->is_null()) return def;
  if (!v->is_array() || v->size() < 2) {
    throw std::runtime_error(std::string("config key '") + key + "' must be a [x, y] pair");
  }
  std::array<int, 2> out{};
  for (size_t i = 0; i < 2; ++i) {
    const auto& item = (*v)[i];
    if (item.is_number()) {
      out[i] = static_cast<int>(item.get<double>());
    } else {
      throw std::runtime_error(std::string("config key '") + key + "' must contain numbers");
    }
  }
  return out;
}

void set_point(Json& j, const char* key, const std::array<int, 2>& point) {
  j[key] = Json::array({point[0], point[1]});
}

}  // namespace

Config Config::from_json(const Json& data) {
  if (!data.is_object()) {
    throw std::runtime_error("config.json must contain a JSON object");
  }
  Config c;
  c.mumu_dir = read_string(data, "mumu_dir", c.mumu_dir);
  c.instance = read_int(data, "instance", c.instance);
  c.adb_port = read_opt_int(data, "adb_port");
  c.package = read_string(data, "package", c.package);
  c.server_name = read_string(data, "server_name", c.server_name);
  c.server_tabs = read_string_list(data, "server_tabs", c.server_tabs);
  c.templates_dir = read_string(data, "templates_dir", c.templates_dir);
  c.screenshots_dir = read_string(data, "screenshots_dir", c.screenshots_dir);
  c.logs_dir = read_string(data, "logs_dir", c.logs_dir);
  c.match_threshold = read_double(data, "match_threshold", c.match_threshold);
  c.delay_min = read_double(data, "delay_min", c.delay_min);
  c.delay_max = read_double(data, "delay_max", c.delay_max);
  c.sleep_scale = read_double(data, "sleep_scale", c.sleep_scale);
  c.check_interval = read_double(data, "check_interval", c.check_interval);
  c.stuck_timeout = read_double(data, "stuck_timeout", c.stuck_timeout);
  c.quest_click_point = read_point(data, "quest_click_point", c.quest_click_point);
  c.quest_click_interval = read_double(data, "quest_click_interval", c.quest_click_interval);
  c.dialogue_skip_point = read_point(data, "dialogue_skip_point", c.dialogue_skip_point);
  c.screenshots_max_files = read_int(data, "screenshots_max_files", c.screenshots_max_files);
  c.screenshots_max_age_days = read_int(data, "screenshots_max_age_days", c.screenshots_max_age_days);
  c.adb_transport = read_string(data, "adb_transport", c.adb_transport);
  c.foreground_cache_ms = read_int(data, "foreground_cache_ms", c.foreground_cache_ms);
  c.match_threads = read_int(data, "match_threads", c.match_threads);
  c.ocr_backend = read_string(data, "ocr_backend", c.ocr_backend);
  return c;
}

Config Config::load(const std::filesystem::path& path) {
  const auto p = path.empty() ? config_path() : path;
  std::error_code ec;
  if (!std::filesystem::exists(p, ec)) return Config{};
  std::string text;
  try {
    text = read_text_file(p);
  } catch (const std::exception& e) {
    throw std::runtime_error(std::string("cannot read config.json: ") + e.what());
  }
  auto parsed = try_parse_json(text);
  if (!parsed) throw std::runtime_error("config.json is not valid JSON");
  return from_json(*parsed);
}

Json Config::to_json() const {
  Json j = Json::object();
  j["mumu_dir"] = mumu_dir;
  j["instance"] = instance;
  if (adb_port) {
    j["adb_port"] = *adb_port;
  } else {
    j["adb_port"] = nullptr;
  }
  j["package"] = package;
  j["server_name"] = server_name;
  j["server_tabs"] = server_tabs;
  j["templates_dir"] = templates_dir;
  j["screenshots_dir"] = screenshots_dir;
  j["logs_dir"] = logs_dir;
  j["match_threshold"] = match_threshold;
  j["delay_min"] = delay_min;
  j["delay_max"] = delay_max;
  j["sleep_scale"] = sleep_scale;
  j["check_interval"] = check_interval;
  j["stuck_timeout"] = stuck_timeout;
  set_point(j, "quest_click_point", quest_click_point);
  j["quest_click_interval"] = quest_click_interval;
  set_point(j, "dialogue_skip_point", dialogue_skip_point);
  j["screenshots_max_files"] = screenshots_max_files;
  j["screenshots_max_age_days"] = screenshots_max_age_days;
  j["adb_transport"] = adb_transport;
  j["foreground_cache_ms"] = foreground_cache_ms;
  j["match_threads"] = match_threads;
  j["ocr_backend"] = ocr_backend;
  return j;
}

std::filesystem::path Config::save(const std::filesystem::path& path) const {
  const auto p = path.empty() ? config_path() : path;
  Json data = Json::object();
  std::error_code ec;
  if (std::filesystem::exists(p, ec)) {
    try {
      const std::string existing = read_text_file(p);
      auto parsed = try_parse_json(existing);
      if (parsed && parsed->is_object()) data = *parsed;
    } catch (...) {
      data = Json::object();
    }
  }
  const Json own = to_json();
  for (auto it = own.begin(); it != own.end(); ++it) {
    data[it.key()] = it.value();
  }
  write_bytes_atomic(p, json_dump_pretty(data), ".config_");
  return p;
}

std::filesystem::path Config::mumu_path() const { return path_from_utf8(mumu_dir); }

std::filesystem::path Config::adb_path() const {
  const auto exe = find_exe(mumu_path(), {"adb.exe"});
  if (!exe) {
    throw std::runtime_error("ไม่พบ adb.exe ใน " + mumu_dir +
                             " — ตรวจสอบ mumu_dir ใน config.json");
  }
  return *exe;
}

std::filesystem::path Config::manager_path() const {
  const auto exe = find_exe(mumu_path(), {"MuMuManager.exe"});
  if (!exe) {
    throw std::runtime_error("ไม่พบ MuMuManager.exe ใน " + mumu_dir +
                             " — ตรวจสอบ mumu_dir ใน config.json");
  }
  return *exe;
}

std::filesystem::path Config::templates_path() const {
  const auto p = resolve_under_root(path_from_utf8(templates_dir));
  std::error_code ec;
  std::filesystem::create_directories(p, ec);
  return p;
}

std::filesystem::path Config::screenshots_path() const {
  const auto p = resolve_under_root(path_from_utf8(screenshots_dir));
  std::error_code ec;
  std::filesystem::create_directories(p, ec);
  return p;
}

std::filesystem::path Config::logs_path() const {
  const auto p = resolve_under_root(path_from_utf8(logs_dir));
  std::error_code ec;
  std::filesystem::create_directories(p, ec);
  return p;
}

namespace {

std::vector<std::filesystem::path> sorted_subdirs(const std::filesystem::path& dir) {
  std::vector<std::filesystem::path> out;
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return out;
  for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code isdir_ec;
    if (it->is_directory(isdir_ec)) out.push_back(it->path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

std::optional<std::filesystem::path> find_exe(const std::filesystem::path& mumu_dir,
                                              const std::vector<std::string>& names) {
  std::error_code ec;
  if (!std::filesystem::exists(mumu_dir, ec)) return std::nullopt;

  std::vector<std::filesystem::path> folders;
  folders.push_back(mumu_dir / L"nx_main");
  folders.push_back(mumu_dir / L"shell");
  // sorted(mumu_dir.glob("nx_device/*/shell"))
  for (const auto& dev : sorted_subdirs(mumu_dir / L"nx_device")) {
    folders.push_back(dev / L"shell");
  }
  // sorted(mumu_dir.glob("*/shell"))
  for (const auto& sub : sorted_subdirs(mumu_dir)) {
    folders.push_back(sub / L"shell");
  }

  for (const auto& folder : folders) {
    for (const auto& name : names) {
      const auto exe = folder / path_from_utf8(name);
      std::error_code file_ec;
      if (std::filesystem::is_regular_file(exe, file_ec)) return exe;
    }
  }

  // Recursive fallback.
  for (const auto& name : names) {
    const auto wide_name = utf8_to_wide(name);
    std::vector<std::filesystem::path> hits;
    std::error_code rec_ec;
    std::filesystem::recursive_directory_iterator it(
        mumu_dir, std::filesystem::directory_options::skip_permission_denied, rec_ec);
    for (std::filesystem::recursive_directory_iterator end; !rec_ec && it != end; it.increment(rec_ec)) {
      std::error_code file_ec;
      if (it->path().filename().wstring() == wide_name && it->is_regular_file(file_ec)) {
        hits.push_back(it->path());
      }
    }
    if (!hits.empty()) {
      std::sort(hits.begin(), hits.end());
      return hits.front();
    }
  }
  return std::nullopt;
}

}  // namespace hail_hydra
