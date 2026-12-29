#include "core/update.h"

#include "core/utf8.h"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace hail_hydra {
namespace {

struct HandleCloser {
  void operator()(void* h) const {
    if (h != nullptr && h != INVALID_HANDLE_VALUE) CloseHandle(static_cast<HANDLE>(h));
  }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

struct InternetCloser {
  void operator()(void* h) const {
    if (h != nullptr) WinHttpCloseHandle(static_cast<HINTERNET>(h));
  }
};
using UniqueInternet = std::unique_ptr<void, InternetCloser>;

std::string trim_copy(std::string_view text) {
  std::size_t first = 0;
  while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
  std::size_t last = text.size();
  while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1]))) --last;
  return std::string(text.substr(first, last - first));
}

bool is_hex_string(std::string_view text) {
  if (text.empty()) return false;
  for (char c : text) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

std::string lower_copy(std::string_view text) {
  std::string out(text);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

std::wstring ascii_lower_wide(std::wstring text) {
  std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) {
    if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c - L'A' + L'a');
    return c;
  });
  return text;
}

struct ParsedUrl {
  std::wstring host;
  std::wstring path;
  INTERNET_PORT port = 0;
};

bool parse_https_url(const std::wstring& url, ParsedUrl* out, std::string& error) {
  const std::wstring scheme = L"https://";
  if (url.size() <= scheme.size() || _wcsnicmp(url.c_str(), scheme.c_str(), scheme.size()) != 0) {
    error = "only https URLs are allowed";
    return false;
  }
  const std::wstring rest = url.substr(scheme.size());
  const std::size_t slash = rest.find(L'/');
  if (slash == std::wstring::npos || slash == 0) {
    error = "invalid HTTPS URL";
    return false;
  }
  std::wstring hostport = rest.substr(0, slash);
  out->path = rest.substr(slash);
  out->port = INTERNET_DEFAULT_HTTPS_PORT;
  const std::size_t colon = hostport.rfind(L':');
  if (colon != std::wstring::npos && hostport.find(L']') == std::wstring::npos) {
    const std::wstring port_text = hostport.substr(colon + 1);
    hostport = hostport.substr(0, colon);
    if (port_text.empty() || port_text.size() > 5) {
      error = "invalid port in URL";
      return false;
    }
    unsigned long value = 0;
    for (wchar_t c : port_text) {
      if (c < L'0' || c > L'9') {
        error = "invalid port in URL";
        return false;
      }
      value = value * 10 + static_cast<unsigned long>(c - L'0');
    }
    if (value == 0 || value > 65535) {
      error = "invalid port in URL";
      return false;
    }
    out->port = static_cast<INTERNET_PORT>(value);
  }
  out->host = hostport;
  if (out->host.empty()) {
    error = "invalid host in URL";
    return false;
  }
  return true;
}

std::string winhttp_error(const char* what, DWORD code) {
  return std::string(what) + " (error " + std::to_string(code) + ")";
}

struct HttpConnection {
  UniqueInternet session;
  UniqueInternet connect;
  UniqueInternet request;
  DWORD status = 0;
  std::uint64_t content_length = 0;
  bool has_content_length = false;

  bool open(const std::wstring& url, std::string& error) {
    ParsedUrl parts;
    if (!parse_https_url(url, &parts, error)) return false;
    session.reset(WinHttpOpen(L"HailHydra-Updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
      error = winhttp_error("WinHttpOpen failed", GetLastError());
      return false;
    }
    WinHttpSetTimeouts(static_cast<HINTERNET>(session.get()), 5000, 8000, 8000, 10000);
    connect.reset(WinHttpConnect(static_cast<HINTERNET>(session.get()), parts.host.c_str(),
                                 parts.port, 0));
    if (!connect) {
      error = winhttp_error("cannot connect to update server", GetLastError());
      return false;
    }
    request.reset(WinHttpOpenRequest(static_cast<HINTERNET>(connect.get()), L"GET",
                                     parts.path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request) {
      error = winhttp_error("cannot create HTTPS request", GetLastError());
      return false;
    }
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(static_cast<HINTERNET>(request.get()), WINHTTP_OPTION_REDIRECT_POLICY,
                     &policy, sizeof(policy));
    if (!WinHttpSendRequest(static_cast<HINTERNET>(request.get()), WINHTTP_NO_ADDITIONAL_HEADERS,
                            0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
      error = winhttp_error("cannot send update request", GetLastError());
      return false;
    }
    if (!WinHttpReceiveResponse(static_cast<HINTERNET>(request.get()), nullptr)) {
      error = winhttp_error("cannot receive update response", GetLastError());
      return false;
    }
    DWORD status_size = sizeof(status);
    if (!WinHttpQueryHeaders(static_cast<HINTERNET>(request.get()),
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                             WINHTTP_NO_HEADER_INDEX)) {
      error = winhttp_error("cannot read HTTP status", GetLastError());
      return false;
    }
    DWORD64 length = 0;
    DWORD length_size = sizeof(length);
    if (WinHttpQueryHeaders(static_cast<HINTERNET>(request.get()),
                            WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
                            WINHTTP_HEADER_NAME_BY_INDEX, &length, &length_size,
                            WINHTTP_NO_HEADER_INDEX)) {
      content_length = static_cast<std::uint64_t>(length);
      has_content_length = true;
    }
    if (status != 200) {
      error = "update server returned HTTP " + std::to_string(status);
      return false;
    }
    return true;
  }
};

std::filesystem::path tar_exe_path() {
  wchar_t dir[MAX_PATH] = {};
  const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return {};
  return std::filesystem::path(std::wstring(dir, n)) / L"tar.exe";
}

std::wstring quote_arg(const std::wstring& value) {
  return L"\"" + value + L"\"";
}

bool read_file_to_string(const std::filesystem::path& path, std::string& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

bool run_process_to_files(const std::filesystem::path& exe, const std::wstring& args,
                          const std::filesystem::path& out_path,
                          const std::filesystem::path& err_path, DWORD& exit_code,
                          std::string& error) {
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE out_handle = CreateFileW(out_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
  if (out_handle == INVALID_HANDLE_VALUE) {
    error = "cannot create process output file";
    return false;
  }
  UniqueHandle out_guard(out_handle);
  HANDLE err_handle = CreateFileW(err_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
  if (err_handle == INVALID_HANDLE_VALUE) {
    error = "cannot create process error file";
    return false;
  }
  UniqueHandle err_guard(err_handle);
  HANDLE nul_handle = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  UniqueHandle nul_guard(nul_handle);

  std::wstring command = L"\"" + exe.wstring() + L"\" " + args;
  std::vector<wchar_t> mutable_cmd(command.begin(), command.end());
  mutable_cmd.push_back(L'\0');
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = out_handle;
  si.hStdError = err_handle;
  si.hStdInput = nul_handle != INVALID_HANDLE_VALUE ? nul_handle : nullptr;
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  if (!ok) {
    error = winhttp_error("cannot start tar.exe", GetLastError());
    return false;
  }
  CloseHandle(pi.hThread);
  WaitForSingleObject(pi.hProcess, 120000);
  if (!GetExitCodeProcess(pi.hProcess, &exit_code)) {
    CloseHandle(pi.hProcess);
    error = winhttp_error("cannot read tar.exe exit code", GetLastError());
    return false;
  }
  CloseHandle(pi.hProcess);
  return true;
}

std::filesystem::path temp_name(const std::filesystem::path& dir, const wchar_t* tag) {
  const auto ticks = GetTickCount64();
  return dir / (std::wstring(L".hh_") + tag + L"_" + std::to_wstring(GetCurrentProcessId()) +
                L"_" + std::to_wstring(ticks) + L".tmp");
}

}  // namespace

// ------------------------------------------------------------------ versions

std::optional<SemanticVersion> parse_semver(std::string_view text) {
  std::string s = trim_copy(text);
  if (!s.empty() && (s.front() == 'v' || s.front() == 'V')) s.erase(s.begin());
  const std::size_t plus = s.find_first_of("+-");
  if (plus != std::string::npos) s.resize(plus);
  std::array<int, 3> parts{0, 0, 0};
  std::size_t pos = 0;
  for (int i = 0; i < 3; ++i) {
    if (pos >= s.size()) return std::nullopt;
    const std::size_t start = pos;
    long long value = 0;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
      value = value * 10 + (s[pos] - '0');
      if (value > 1000000) return std::nullopt;
      ++pos;
    }
    if (pos == start) return std::nullopt;
    parts[static_cast<std::size_t>(i)] = static_cast<int>(value);
    if (i < 2) {
      if (pos >= s.size() || s[pos] != '.') return std::nullopt;
      ++pos;
    }
  }
  if (pos != s.size()) return std::nullopt;
  SemanticVersion out;
  out.major = parts[0];
  out.minor = parts[1];
  out.patch = parts[2];
  return out;
}

int compare_semver(const SemanticVersion& a, const SemanticVersion& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  return 0;
}

// ------------------------------------------------------------------ manifest

UpdateManifest parse_update_manifest(const Json& json) {
  if (!json.is_object()) throw std::runtime_error("update manifest must be a JSON object");
  const auto get_string = [&](const char* key, bool required) -> std::string {
    auto it = json.find(key);
    if (it == json.end() || it->is_null()) {
      if (required) throw std::runtime_error(std::string("update manifest missing '") + key + "'");
      return {};
    }
    if (!it->is_string()) {
      throw std::runtime_error(std::string("update manifest field '") + key + "' must be a string");
    }
    return it->get<std::string>();
  };
  UpdateManifest m;
  auto schema_it = json.find("schema");
  if (schema_it == json.end() || !schema_it->is_number_integer() ||
      schema_it->get<long long>() != 1) {
    throw std::runtime_error("unsupported update manifest schema");
  }
  m.schema = 1;
  const std::string version_text = trim_copy(get_string("version", true));
  const auto version = parse_semver(version_text);
  if (!version) throw std::runtime_error("update manifest version is not valid semver");
  if (version->str() != version_text) {
    throw std::runtime_error("update manifest version must be X.Y.Z");
  }
  m.version = version_text;
  m.tag = trim_copy(get_string("tag", true));
  if (m.tag != "v" + m.version) {
    throw std::runtime_error("update manifest tag does not match version");
  }
  m.asset = trim_copy(get_string("asset", true));
  if (m.asset.empty() || m.asset.size() > 128 || m.asset.find_first_of("/\\") != std::string::npos ||
      m.asset == "." || m.asset == ".." || m.asset.find("..") != std::string::npos) {
    throw std::runtime_error("update manifest asset name is invalid");
  }
  for (char c : m.asset) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) throw std::runtime_error("update manifest asset name has invalid characters");
  }
  if (m.asset.size() < 4 || m.asset.substr(m.asset.size() - 4) != ".zip") {
    throw std::runtime_error("update manifest asset must be a .zip");
  }
  m.sha256 = lower_copy(trim_copy(get_string("sha256", true)));
  if (m.sha256.size() != 64 || !is_hex_string(m.sha256)) {
    throw std::runtime_error("update manifest sha256 must be 64 hex characters");
  }
  auto size_it = json.find("size");
  if (size_it == json.end() || !size_it->is_number_integer()) {
    throw std::runtime_error("update manifest missing numeric 'size'");
  }
  const auto size_value = size_it->get<long long>();
  if (size_value <= 0) throw std::runtime_error("update manifest size must be positive");
  m.size = static_cast<std::uint64_t>(size_value);
  m.notes = get_string("notes", false);
  m.published_at = get_string("published_at", false);
  return m;
}

UpdateManifest parse_update_manifest_text(std::string_view text) {
  auto parsed = try_parse_json(text);
  if (!parsed) throw std::runtime_error("update manifest is not valid JSON");
  return parse_update_manifest(*parsed);
}

std::string update_package_url(const UpdateManifest& manifest) {
  return std::string("https://github.com/") + kUpdateRepo + "/releases/download/" + manifest.tag +
         "/" + manifest.asset;
}

bool is_newer_version(const UpdateManifest& manifest, std::string_view current_version) {
  const auto latest = parse_semver(manifest.version);
  const auto current = parse_semver(current_version);
  if (!latest || !current) return false;
  return compare_semver(*latest, *current) > 0;
}

// ------------------------------------------------------------------ HTTP

HttpTextResult http_get_text(const std::wstring& url, std::size_t max_bytes) {
  HttpTextResult result;
  HttpConnection conn;
  if (!conn.open(url, result.error)) {
    result.status = static_cast<int>(conn.status);
    return result;
  }
  result.status = static_cast<int>(conn.status);
  std::string body;
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(static_cast<HINTERNET>(conn.request.get()), &available)) {
      result.error = winhttp_error("cannot read update response", GetLastError());
      result.body.clear();
      return result;
    }
    if (available == 0) break;
    if (body.size() + available > max_bytes) {
      result.error = "update manifest is too large";
      result.body.clear();
      return result;
    }
    std::vector<char> chunk(available);
    DWORD read = 0;
    if (!WinHttpReadData(static_cast<HINTERNET>(conn.request.get()), chunk.data(), available,
                         &read)) {
      result.error = winhttp_error("cannot read update response body", GetLastError());
      result.body.clear();
      return result;
    }
    if (read == 0) break;
    body.append(chunk.data(), read);
  }
  result.ok = true;
  result.body = std::move(body);
  return result;
}

HttpDownloadResult http_download_file(const std::wstring& url,
                                      const std::filesystem::path& dest,
                                      std::uint64_t expected_size,
                                      const UpdateProgressFn& progress,
                                      const std::function<bool()>& cancelled) {
  HttpDownloadResult result;
  HttpConnection conn;
  if (!conn.open(url, result.error)) return result;
  std::error_code ec;
  if (!dest.parent_path().empty()) std::filesystem::create_directories(dest.parent_path(), ec);
  HANDLE file = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    result.error = "cannot create update download file";
    return result;
  }
  UniqueHandle file_guard(file);
  const std::uint64_t total = conn.has_content_length && conn.content_length > 0
                                  ? conn.content_length
                                  : expected_size;
  std::uint64_t received = 0;
  std::uint64_t last_reported = 0;
  ULONGLONG last_time = 0;
  if (progress) progress(0, total);
  for (;;) {
    if (cancelled && cancelled()) {
      result.cancelled = true;
      result.error = "cancelled";
      break;
    }
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(static_cast<HINTERNET>(conn.request.get()), &available)) {
      result.error = winhttp_error("cannot read update download", GetLastError());
      break;
    }
    if (available == 0) {
      result.ok = true;
      break;
    }
    std::vector<char> chunk(available);
    DWORD read = 0;
    if (!WinHttpReadData(static_cast<HINTERNET>(conn.request.get()), chunk.data(), available,
                         &read)) {
      result.error = winhttp_error("cannot read update download body", GetLastError());
      break;
    }
    if (read == 0) {
      result.ok = true;
      break;
    }
    DWORD written = 0;
    if (!WriteFile(file, chunk.data(), read, &written, nullptr) || written != read) {
      result.error = "cannot write update download";
      break;
    }
    received += read;
    const ULONGLONG now = GetTickCount64();
    if (progress && (received - last_reported >= 128 * 1024 || now - last_time >= 100 ||
                     received == total)) {
      progress(received, total);
      last_reported = received;
      last_time = now;
    }
  }
  file_guard.reset();
  if (!result.ok) {
    DeleteFileW(dest.c_str());
    return result;
  }
  if (total > 0 && received != total) {
    result.ok = false;
    result.error = "update download is incomplete";
    DeleteFileW(dest.c_str());
    return result;
  }
  if (progress) progress(received, total);
  return result;
}

// ------------------------------------------------------------------ sha256

std::string sha256_file_hex(const std::filesystem::path& path, std::string* error) {
  const auto fail = [&](const std::string& message) {
    if (error) *error = message;
    return std::string();
  };
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return fail("cannot open file for SHA-256");
  UniqueHandle file_guard(file);

  BCRYPT_ALG_HANDLE alg = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
    return fail("cannot open SHA-256 provider");
  }
  struct AlgGuard {
    BCRYPT_ALG_HANDLE h;
    ~AlgGuard() {
      if (h) BCryptCloseAlgorithmProvider(h, 0);
    }
  } alg_guard{alg};
  DWORD hash_len = 0;
  DWORD got = 0;
  if (BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len),
                        sizeof(hash_len), &got, 0) < 0 ||
      hash_len == 0 || hash_len > 64) {
    return fail("cannot query SHA-256 length");
  }
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) < 0) {
    return fail("cannot initialize SHA-256");
  }
  struct HashGuard {
    BCRYPT_HASH_HANDLE h;
    ~HashGuard() {
      if (h) BCryptDestroyHash(h);
    }
  } hash_guard{hash};

  std::vector<unsigned char> buf(64 * 1024);
  for (;;) {
    DWORD read = 0;
    if (!ReadFile(file, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr)) {
      return fail("cannot read file for SHA-256");
    }
    if (read == 0) break;
    if (BCryptHashData(hash, buf.data(), read, 0) < 0) return fail("SHA-256 failed");
  }
  std::vector<unsigned char> digest(hash_len);
  if (BCryptFinishHash(hash, digest.data(), hash_len, 0) < 0) return fail("SHA-256 failed");
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(hash_len * 2);
  for (unsigned char byte : digest) {
    out.push_back(kHex[byte >> 4]);
    out.push_back(kHex[byte & 0x0F]);
  }
  if (error) error->clear();
  return out;
}

// ------------------------------------------------------------------ zip

bool is_safe_zip_entry(const std::string& name) {
  if (name.empty()) return false;
  if (name.front() == '/' || name.front() == '\\') return false;
  if (name.size() >= 2 && std::isalpha(static_cast<unsigned char>(name[0])) && name[1] == ':') {
    return false;
  }
  std::size_t start = 0;
  while (start <= name.size()) {
    std::size_t end = name.find_first_of("/\\", start);
    if (end == std::string::npos) end = name.size();
    const std::string_view part(name.data() + start, end - start);
    if (part == "..") return false;
    if (end == name.size()) break;
    start = end + 1;
  }
  return true;
}

bool extract_zip_safely(const std::filesystem::path& archive,
                        const std::filesystem::path& dest, std::string& error) {
  const auto tar = tar_exe_path();
  std::error_code ec;
  if (tar.empty() || !std::filesystem::is_regular_file(tar, ec)) {
    error = "Windows tar.exe was not found";
    return false;
  }
  if (!std::filesystem::is_regular_file(archive, ec)) {
    error = "update archive is missing";
    return false;
  }
  const std::filesystem::path tmp_dir = archive.parent_path();
  const std::filesystem::path list_out = temp_name(tmp_dir, L"list_out");
  const std::filesystem::path list_err = temp_name(tmp_dir, L"list_err");
  const auto cleanup = [&]() {
    std::error_code ignored;
    std::filesystem::remove(list_out, ignored);
    std::filesystem::remove(list_err, ignored);
  };

  DWORD exit_code = 0;
  const std::wstring list_args = L"-tf " + quote_arg(archive.wstring());
  if (!run_process_to_files(tar, list_args, list_out, list_err, exit_code, error)) {
    cleanup();
    return false;
  }
  std::string list_text;
  std::string list_error;
  read_file_to_string(list_out, list_text);
  read_file_to_string(list_err, list_error);
  if (exit_code != 0) {
    cleanup();
    error = "cannot list update archive";
    if (!list_error.empty()) error += ": " + trim_copy(list_error);
    return false;
  }
  std::size_t line_start = 0;
  while (line_start <= list_text.size()) {
    std::size_t line_end = list_text.find('\n', line_start);
    if (line_end == std::string::npos) line_end = list_text.size();
    std::string line = list_text.substr(line_start, line_end - line_start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty() && !is_safe_zip_entry(line)) {
      cleanup();
      error = "update archive contains an unsafe path";
      return false;
    }
    if (line_end == list_text.size()) break;
    line_start = line_end + 1;
  }
  cleanup();

  std::filesystem::create_directories(dest, ec);
  if (ec) {
    error = "cannot create update extraction directory";
    return false;
  }
  const std::filesystem::path extract_out = temp_name(tmp_dir, L"extract_out");
  const std::filesystem::path extract_err = temp_name(tmp_dir, L"extract_err");
  const std::wstring extract_args =
      L"-xf " + quote_arg(archive.wstring()) + L" -C " + quote_arg(dest.wstring());
  const bool ran = run_process_to_files(tar, extract_args, extract_out, extract_err, exit_code, error);
  std::string extract_error;
  read_file_to_string(extract_err, extract_error);
  std::error_code ignored;
  std::filesystem::remove(extract_out, ignored);
  std::filesystem::remove(extract_err, ignored);
  if (!ran) return false;
  if (exit_code != 0) {
    error = "cannot extract update archive";
    if (!extract_error.empty()) error += ": " + trim_copy(extract_error);
    return false;
  }
  return true;
}

bool validate_update_payload(const std::filesystem::path& payload_dir, std::string& error) {
  std::error_code ec;
  if (!std::filesystem::is_directory(payload_dir, ec)) {
    error = "update payload folder is missing";
    return false;
  }
  const char* required_files[] = {
      "hail-hydra-gui.exe", "hail-hydra.exe", "hail-hydra-updater.exe",
      "bot\\ocr.ps1",       "config.json",
  };
  for (const char* rel : required_files) {
    const auto path = payload_dir / std::filesystem::path(utf8_to_wide(rel));
    if (!std::filesystem::is_regular_file(path, ec)) {
      error = std::string("update payload is missing ") + rel;
      return false;
    }
  }
  const char* required_dirs[] = {"templates", "assets", "modes\\harvest\\templates"};
  for (const char* rel : required_dirs) {
    const auto path = payload_dir / std::filesystem::path(utf8_to_wide(rel));
    if (!std::filesystem::is_directory(path, ec)) {
      error = std::string("update payload is missing folder ") + rel;
      return false;
    }
  }
  if (!std::filesystem::is_regular_file(payload_dir / L"modes" / L"harvest" / L"config.json", ec)) {
    error = "update payload is missing modes\\harvest\\config.json";
    return false;
  }
  return true;
}

// ------------------------------------------------------------------ workspace

std::filesystem::path updater_local_root() {
  std::wstring buf(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf.data(),
                                            static_cast<DWORD>(buf.size()));
    if (n > 0 && n < buf.size()) {
      buf.resize(n);
      return std::filesystem::path(buf) / L"HailHydra";
    }
    if (n > 0 && buf.size() < 32768) {
      buf.resize(n + 1);
      continue;
    }
    break;
  }
  wchar_t profile[MAX_PATH] = {};
  const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    return std::filesystem::path(std::wstring(profile, n)) / L"AppData" / L"Local" / L"HailHydra";
  }
  std::error_code ec;
  return std::filesystem::temp_directory_path(ec) / L"HailHydra";
}

std::string update_install_key(const std::filesystem::path& install_dir) {
  std::error_code ec;
  std::filesystem::path normalized = std::filesystem::absolute(install_dir, ec);
  if (ec) normalized = install_dir;
  normalized = normalized.lexically_normal();
  std::wstring text = ascii_lower_wide(normalized.wstring());
  while (!text.empty() && (text.back() == L'\\' || text.back() == L'/')) text.pop_back();
  std::uint64_t hash = 14695981039346656037ULL;
  for (wchar_t ch : text) {
    const std::uint32_t value = static_cast<std::uint32_t>(ch);
    for (int shift = 0; shift < 32; shift += 8) {
      hash ^= (value >> shift) & 0xFFu;
      hash *= 1099511628211ULL;
    }
  }
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(16);
  for (int shift = 60; shift >= 0; shift -= 4) {
    out.push_back(kHex[(hash >> shift) & 0xF]);
  }
  return out;
}

std::filesystem::path update_work_dir(const std::filesystem::path& install_dir) {
  return updater_local_root() / L"updates" / utf8_to_wide(update_install_key(install_dir));
}

std::filesystem::path update_backup_dir(const std::filesystem::path& install_dir,
                                        std::string_view stamp) {
  return updater_local_root() / L"backups" / utf8_to_wide(update_install_key(install_dir)) /
         utf8_to_wide(stamp);
}

}  // namespace hail_hydra
