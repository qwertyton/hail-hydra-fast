#pragma once

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace hail_hydra {

// ordered_json preserves key insertion order like Python dicts (needed so
// config.json / state.json / accounts.json round-trip with Python-like order).
using Json = nlohmann::ordered_json;

// Python json.loads with UTF-8 BOM tolerance; empty/nullopt on parse error.
inline std::optional<Json> try_parse_json(std::string_view text) {
  try {
    return Json::parse(text.begin(), text.end());
  } catch (...) {
    return std::nullopt;
  }
}

// JSON string as Python would render it in json.dumps(..., ensure_ascii=False).
inline std::string json_dump_pretty(const Json& j) {
  return j.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

// str(value) style conversion used for loose JSON field coercion (matches
// Python's `str(item.get("x") or "")` semantics closely enough).
inline std::string json_to_string(const Json& j) {
  if (j.is_null()) return {};
  if (j.is_string()) return j.get<std::string>();
  if (j.is_boolean()) return j.get<bool>() ? "True" : "False";
  if (j.is_number_integer()) return std::to_string(j.get<long long>());
  if (j.is_number_unsigned()) return std::to_string(j.get<unsigned long long>());
  if (j.is_number_float()) return j.dump();
  return j.dump();
}

}  // namespace hail_hydra
