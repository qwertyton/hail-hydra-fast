#pragma once

// Small Python-semantics helpers shared by the automation engine files.

#include "core/json_util.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>
#include <string_view>

namespace hail_hydra::bot_detail {

inline bool json_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

// Python str(value) for JSON-decoded values (used for ids / log formatting).
inline std::string json_py_str(const Json& v) {
  if (v.is_null()) return "None";
  if (v.is_boolean()) return v.get<bool>() ? "True" : "False";
  if (v.is_string()) return v.get<std::string>();
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number_unsigned()) return std::to_string(v.get<unsigned long long>());
  if (v.is_number_float()) {
    const double d = v.get<double>();
    if (d == static_cast<double>(static_cast<long long>(d))) {
      return std::to_string(static_cast<long long>(d)) + ".0";
    }
    return v.dump();
  }
  if (v.is_array()) {
    std::string out = "[";
    bool first = true;
    for (const auto& item : v) {
      if (!first) out += ", ";
      first = false;
      if (item.is_string()) {
        out += "'" + item.get<std::string>() + "'";
      } else {
        out += json_py_str(item);
      }
    }
    out += "]";
    return out;
  }
  if (v.is_object()) return v.dump();
  return v.dump();
}

inline std::string json_truthy_str_or_empty(const Json& v) {
  return json_truthy(v) ? json_py_str(v) : std::string();
}

inline std::string strip_ws(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  auto is_ws = [](unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
  };
  while (b < e && is_ws(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && is_ws(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

// Python int(value) coercion for JSON scalars (throws std::invalid_argument on failure).
inline int json_to_int(const Json& v) {
  if (v.is_boolean()) return v.get<bool>() ? 1 : 0;
  if (v.is_number_integer()) return static_cast<int>(v.get<long long>());
  if (v.is_number_unsigned()) return static_cast<int>(v.get<unsigned long long>());
  if (v.is_number_float()) return static_cast<int>(v.get<double>());
  if (v.is_string()) {
    const std::string s = strip_ws(v.get<std::string>());
    if (s.empty()) throw std::invalid_argument("invalid literal for int()");
    size_t idx = 0;
    long long value = 0;
    try {
      value = std::stoll(s, &idx, 10);
    } catch (...) {
      throw std::invalid_argument("invalid literal for int()");
    }
    if (idx != s.size()) throw std::invalid_argument("invalid literal for int()");
    return static_cast<int>(value);
  }
  throw std::invalid_argument("int() argument must be a string or a number, not 'NoneType'");
}

}  // namespace hail_hydra::bot_detail
