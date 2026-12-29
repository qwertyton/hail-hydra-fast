#include "core/accounts.h"

#include "core/json_util.h"
#include "core/paths.h"
#include "core/utf8.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>

namespace hail_hydra {

namespace {

std::string strip(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  auto is_space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; };
  while (b < e && is_space(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && is_space(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

std::vector<std::string> split_lines(const std::string& text) {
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

std::string py_repr(const std::string& s) {
  std::string out = "'";
  for (const char c : s) {
    if (c == '\\') {
      out += "\\\\";
    } else if (c == '\'') {
      out += "\\'";
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if (c == '\t') {
      out += "\\t";
    } else {
      out.push_back(c);
    }
  }
  out.push_back('\'');
  return out;
}

std::string lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool json_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

std::string json_str_or(const Json& item, const char* key, const std::string& fallback) {
  if (!item.is_object()) return fallback;
  auto it = item.find(key);
  if (it == item.end() || !json_truthy(*it)) return fallback;
  return json_to_string(*it);
}

std::vector<Account> load_txt(const std::filesystem::path& p) {
  const std::string text = read_text_file(p);  // strips BOM like utf-8-sig
  std::vector<Account> accounts;
  std::set<std::string> seen;
  const auto lines = split_lines(text);
  for (size_t idx = 0; idx < lines.size(); ++idx) {
    const std::string raw = lines[idx];
    const std::string line = strip(raw);
    if (line.empty() || line[0] == '#') continue;

    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
      const size_t comma = line.find(',', start);
      if (comma == std::string::npos) {
        parts.push_back(line.substr(start));
        break;
      }
      parts.push_back(line.substr(start, comma - start));
      start = comma + 1;
    }
    const std::string acc_id = strip(parts[0]);
    const std::string password = parts.size() > 1 ? strip(parts[1]) : std::string();
    std::string note;
    if (parts.size() > 2) {
      note = strip(parts[2]);
      for (size_t k = 3; k < parts.size(); ++k) {
        note += "," + strip(parts[k]);
      }
    }
    if (acc_id.empty() || password.empty()) {
      throw std::runtime_error("บรรทัดที่ " + std::to_string(idx + 1) + " ใน " +
                               path_to_utf8(p.filename()) +
                               " ต้องเป็นรูปแบบ id,pass (พบ: " + py_repr(raw) + ")");
    }
    std::string name = acc_id;
    if (seen.count(name) != 0) {
      int i = 2;
      while (seen.count(acc_id + "#" + std::to_string(i)) != 0) ++i;
      name = acc_id + "#" + std::to_string(i);
    }
    seen.insert(name);
    accounts.push_back(Account{name, acc_id, password, note});
  }
  if (accounts.empty()) {
    throw std::runtime_error("ไม่พบบัญชีใน " + path_to_utf8(p) +
                             " — เพิ่มบรรทัดรูปแบบ id,pass อย่างน้อย 1 บรรทัด");
  }
  return accounts;
}

std::vector<Account> load_json(const std::filesystem::path& p) {
  const std::string text = read_text_file(p);
  Json data;
  try {
    data = Json::parse(text);
  } catch (const std::exception& e) {
    throw std::runtime_error("ไฟล์ " + path_to_utf8(p) + " ไม่ใช่ JSON ที่ถูกต้อง: " + e.what());
  }
  const Json* items = nullptr;
  if (data.is_object()) {
    auto it = data.find("accounts");
    if (it != data.end()) items = &(*it);
  } else {
    items = &data;
  }
  if (!items || !items->is_array()) {
    throw std::runtime_error("ในไฟล์ต้องมีคีย์ 'accounts' เป็นรายการ (list)");
  }
  std::vector<Account> accounts;
  std::set<std::string> seen;
  int i = 0;
  for (const auto& item : *items) {
    ++i;
    if (!item.is_object()) {
      throw std::runtime_error("รายการบัญชีที่ " + std::to_string(i) + " ต้องเป็น object");
    }
    const std::string name = strip(json_str_or(item, "name", "account" + std::to_string(i)));
    const std::string acc_id = strip(json_str_or(item, "id", ""));
    const std::string password = json_str_or(item, "password", "");
    if (acc_id.empty() || password.empty()) {
      throw std::runtime_error("บัญชีที่ " + std::to_string(i) + " (" + name +
                               ") ต้องมีทั้ง id และ password");
    }
    if (seen.count(name) != 0) {
      throw std::runtime_error("ชื่อบัญชีซ้ำ: " + name);
    }
    seen.insert(name);
    accounts.push_back(Account{name, acc_id, password, json_str_or(item, "note", "")});
  }
  return accounts;
}

}  // namespace

std::filesystem::path resolve_accounts_path_in(const std::filesystem::path& dir) {
  std::error_code ec;
  const auto txt = dir / L"accounts.txt";
  if (std::filesystem::exists(txt, ec)) return txt;
  const auto json = dir / L"accounts.json";
  if (std::filesystem::exists(json, ec)) return json;
  throw std::runtime_error("ไม่พบไฟล์บัญชี accounts.txt หรือ accounts.json — "
                           "สร้าง accounts.txt แล้วใส่บรรทัดรูปแบบ id,pass");
}

std::filesystem::path resolve_accounts_path(const std::filesystem::path& path) {
  if (!path.empty()) return path;
  std::error_code ec;
  if (std::filesystem::exists(accounts_txt_path(), ec)) return accounts_txt_path();
  if (std::filesystem::exists(accounts_json_path(), ec)) return accounts_json_path();
  throw std::runtime_error("ไม่พบไฟล์บัญชี accounts.txt หรือ accounts.json — "
                           "สร้าง accounts.txt แล้วใส่บรรทัดรูปแบบ id,pass");
}

std::vector<Account> load_accounts(const std::filesystem::path& path) {
  const auto p = resolve_accounts_path(path);
  std::error_code ec;
  if (!std::filesystem::exists(p, ec)) {
    throw std::runtime_error("ไม่พบไฟล์บัญชี " + path_to_utf8(p) +
                             " — สร้างไฟล์แล้วใส่บรรทัดรูปแบบ id,pass");
  }
  if (lower_ascii(path_to_utf8(p.extension())) == ".json") return load_json(p);
  return load_txt(p);
}

std::filesystem::path save_accounts(const std::vector<Account>& accounts,
                                    const std::filesystem::path& path) {
  if (accounts.empty()) {
    throw std::runtime_error("ต้องมีบัญชีอย่างน้อย 1 บัญชี");
  }
  std::filesystem::path p;
  if (path.empty()) {
    try {
      p = resolve_accounts_path({});
    } catch (...) {
      p = accounts_txt_path();
    }
  } else {
    p = path;
  }

  std::set<std::string> seen;
  int i = 0;
  for (const auto& a : accounts) {
    ++i;
    const std::string acc_id = strip(a.id);
    const std::string& password = a.password;
    const std::string note = strip(a.note);
    if (acc_id.empty()) {
      throw std::runtime_error("บัญชีที่ " + std::to_string(i) + " ต้องมี id");
    }
    if (password.empty()) {
      throw std::runtime_error("บัญชีที่ " + std::to_string(i) + " (" + acc_id +
                               ") ต้องมีรหัสผ่าน");
    }
    auto has_bad = [](const std::string& s) {
      return s.find(',') != std::string::npos || s.find('\n') != std::string::npos ||
             s.find('\r') != std::string::npos;
    };
    if (has_bad(acc_id)) {
      throw std::runtime_error("บัญชีที่ " + std::to_string(i) + " (" + acc_id +
                               "): id ต้องไม่มีเครื่องหมาย , หรือขึ้นบรรทัดใหม่");
    }
    if (has_bad(password)) {
      throw std::runtime_error("บัญชีที่ " + std::to_string(i) + " (" + acc_id +
                               "): รหัสผ่าน ต้องไม่มีเครื่องหมาย , หรือขึ้นบรรทัดใหม่");
    }
    const std::string name = a.name.empty() ? acc_id : a.name;
    if (seen.count(name) != 0) {
      throw std::runtime_error("ชื่อบัญชีซ้ำ: " + name);
    }
    seen.insert(name);
  }

  ensure_parent_dir(p);
  std::string content;
  if (lower_ascii(path_to_utf8(p.extension())) == ".json") {
    Json data = Json::object();
    Json arr = Json::array();
    for (const auto& a : accounts) {
      Json item = Json::object();
      item["name"] = a.name.empty() ? a.id : a.name;
      item["id"] = strip(a.id);
      item["password"] = a.password;
      item["note"] = strip(a.note);
      arr.push_back(std::move(item));
    }
    data["accounts"] = std::move(arr);
    content = json_dump_pretty(data);
  } else {
    std::vector<std::string> lines;
    std::error_code ec;
    if (std::filesystem::exists(p, ec)) {
      try {
        const std::string existing = read_text_file(p);
        for (const auto& line : split_lines(existing)) {
          if (strip(line).rfind("#", 0) == 0) {
            lines.push_back(line);
          } else {
            break;
          }
        }
      } catch (...) {
      }
    }
    for (const auto& a : accounts) {
      const std::string acc_id = strip(a.id);
      const std::string password = a.password;
      std::string note = strip(a.note);
      std::replace(note.begin(), note.end(), '\r', ' ');
      std::replace(note.begin(), note.end(), '\n', ' ');
      if (!note.empty()) {
        lines.push_back(acc_id + "," + password + "," + note);
      } else {
        lines.push_back(acc_id + "," + password);
      }
    }
    content.clear();
    for (const auto& line : lines) {
      content += line;
      content.push_back('\n');
    }
  }
  write_bytes_atomic(p, content, ".accounts_");
  return p;
}

std::string mask_secret(const std::string& value) {
  // Count UTF-8 code points (Python len on str).
  std::vector<size_t> starts;
  for (size_t i = 0; i < value.size();) {
    starts.push_back(i);
    const unsigned char c = static_cast<unsigned char>(value[i]);
    if (c < 0x80) {
      i += 1;
    } else if ((c >> 5) == 0x6) {
      i += 2;
    } else if ((c >> 4) == 0xE) {
      i += 3;
    } else if ((c >> 3) == 0x1E) {
      i += 4;
    } else {
      i += 1;
    }
    if (i > value.size()) i = value.size();
  }
  const size_t n = starts.size();
  if (n <= 2) return std::string(n, '*');
  const size_t first_end = starts.size() >= 2 ? starts[1] : value.size();
  const size_t last_start = starts.back();
  return value.substr(0, first_end) + std::string(n - 2, '*') + value.substr(last_start);
}

}  // namespace hail_hydra
