#pragma once

// Path rules shared by the updater helper, the GUI controller and tests.
// Header-only and dependency-free so the tiny helper executable can include it
// without pulling in OpenCV/nlohmann.

#include <string>
#include <string_view>

namespace hail_hydra {

// True when a relative path inside the install folder is user-owned and must
// never be overwritten by an update.
inline bool update_path_is_preserved(std::wstring_view relative_path) {
  std::wstring normalized;
  normalized.reserve(relative_path.size());
  for (wchar_t c : relative_path) {
    if (c == L'\\') {
      normalized.push_back(L'/');
    } else if (c >= L'A' && c <= L'Z') {
      normalized.push_back(static_cast<wchar_t>(c - L'A' + L'a'));
    } else {
      normalized.push_back(c);
    }
  }
  while (normalized.rfind(L"./", 0) == 0) normalized.erase(0, 2);
  while (!normalized.empty() && normalized.front() == L'/') normalized.erase(normalized.begin());
  if (normalized.empty()) return true;

  static constexpr std::wstring_view kExact[] = {
      L"config.json",
      L"accounts.txt",
      L"accounts.json",
      L"state.json",
      L"modes/harvest/config.json",
      L"modes/harvest/status.json",
      L"modes/harvest/worker.pid",
      L"modes/harvest/stop.flag",
      L"modes/harvest/accounts.txt",
      L"modes/harvest/accounts.json",
      L"modes/harvest/state.json",
  };
  for (const auto exact : kExact) {
    if (normalized == exact) return true;
  }
  static constexpr std::wstring_view kPrefixes[] = {
      L"logs/",
      L"screenshots/",
  };
  for (const auto prefix : kPrefixes) {
    if (normalized.rfind(prefix, 0) == 0) return true;
  }
  return false;
}

}  // namespace hail_hydra
