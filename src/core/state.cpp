#include "core/state.h"

#include "core/paths.h"
#include "core/utf8.h"

#include <array>
#include <string_view>

namespace hail_hydra {

namespace {

constexpr std::array<std::string_view, 9> kStateKeys = {
    "current_index", "current_id",      "done_ids",
    "trial_entered_ids", "class2_pending", "switch_phase",
    "target_index",  "last_screen",     "updated_at",
};

}  // namespace

Json default_state() {
  Json s = Json::object();
  s["current_index"] = -1;
  s["current_id"] = "";
  s["done_ids"] = Json::array();
  s["trial_entered_ids"] = Json::array();
  s["class2_pending"] = false;
  s["switch_phase"] = nullptr;
  s["target_index"] = nullptr;
  s["last_screen"] = "";
  s["updated_at"] = "";
  return s;
}

Json load_state(const std::filesystem::path& path) {
  const auto p = path.empty() ? state_path() : path;
  Json state = default_state();
  std::error_code ec;
  if (std::filesystem::exists(p, ec)) {
    try {
      const std::string text = read_text_file(p);
      auto parsed = try_parse_json(text);
      if (parsed && parsed->is_object()) {
        for (const auto key : kStateKeys) {
          auto it = parsed->find(std::string(key));
          if (it != parsed->end()) state[std::string(key)] = *it;
        }
      }
    } catch (...) {
      state = default_state();
    }
  }
  if (!state["done_ids"].is_array()) state["done_ids"] = Json::array();
  if (!state["trial_entered_ids"].is_array()) state["trial_entered_ids"] = Json::array();
  return state;
}

Json save_state(const Json& state, const std::filesystem::path& path) {
  const auto p = path.empty() ? state_path() : path;
  const Json defaults = default_state();
  Json out = Json::object();
  for (const auto key : kStateKeys) {
    const std::string k(key);
    if (state.is_object() && state.contains(k)) {
      out[k] = state[k];
    } else {
      out[k] = defaults[k];
    }
  }
  out["updated_at"] = local_time_string("%Y-%m-%d %H:%M:%S");
  write_bytes_atomic(p, json_dump_pretty(out), ".state_");
  return out;
}

Json update_state(const Json& changes, const std::filesystem::path& path) {
  Json st = load_state(path);
  if (changes.is_object()) {
    for (auto it = changes.begin(); it != changes.end(); ++it) {
      st[it.key()] = it.value();
    }
  }
  return save_state(st, path);
}

}  // namespace hail_hydra
