#pragma once

// In-app updater support: release manifest, GitHub download/extraction and
// staging helpers shared by the GUI controller and tests.

#include "core/json_util.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace hail_hydra {

inline constexpr const char* kUpdateRepo = "qwertyton/hail-hydra-fast";
inline constexpr const char* kUpdateManifestUrl =
    "https://github.com/qwertyton/hail-hydra-fast/releases/latest/download/update.json";

struct SemanticVersion {
  int major = 0;
  int minor = 0;
  int patch = 0;

  std::string str() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
  }
};

// Parses "X.Y.Z" / "vX.Y.Z" (pre-release/build suffixes are ignored).
std::optional<SemanticVersion> parse_semver(std::string_view text);
int compare_semver(const SemanticVersion& a, const SemanticVersion& b);

struct UpdateManifest {
  int schema = 1;
  std::string version;
  std::string tag;
  std::string asset;
  std::string sha256;  // lowercase hex
  std::uint64_t size = 0;
  std::string notes;
  std::string published_at;
};

UpdateManifest parse_update_manifest(const Json& json);
UpdateManifest parse_update_manifest_text(std::string_view text);
std::string update_package_url(const UpdateManifest& manifest);
bool is_newer_version(const UpdateManifest& manifest, std::string_view current_version);

struct HttpTextResult {
  bool ok = false;
  int status = 0;
  std::string body;
  std::string error;
};

// HTTPS GET with WinHTTP (redirects allowed as long as they stay on HTTPS).
HttpTextResult http_get_text(const std::wstring& url, std::size_t max_bytes = 256 * 1024);

using UpdateProgressFn = std::function<void(std::uint64_t received, std::uint64_t total)>;

struct HttpDownloadResult {
  bool ok = false;
  bool cancelled = false;
  std::string error;
};

HttpDownloadResult http_download_file(const std::wstring& url,
                                      const std::filesystem::path& dest,
                                      std::uint64_t expected_size,
                                      const UpdateProgressFn& progress,
                                      const std::function<bool()>& cancelled);

std::string sha256_file_hex(const std::filesystem::path& path, std::string* error = nullptr);

bool is_safe_zip_entry(const std::string& name);
// Lists the archive, rejects absolute/parent-traversal entries, then extracts
// with the Windows built-in tar.exe into dest.
bool extract_zip_safely(const std::filesystem::path& archive,
                        const std::filesystem::path& dest, std::string& error);

// Checks the extracted payload has the files an update needs to run.
bool validate_update_payload(const std::filesystem::path& payload_dir, std::string& error);

// %LOCALAPPDATA%\HailHydra
std::filesystem::path updater_local_root();
// Stable per-install-directory key (FNV-1a of the normalized lowercase path).
std::string update_install_key(const std::filesystem::path& install_dir);
std::filesystem::path update_work_dir(const std::filesystem::path& install_dir);
std::filesystem::path update_backup_dir(const std::filesystem::path& install_dir,
                                        std::string_view stamp);

}  // namespace hail_hydra
