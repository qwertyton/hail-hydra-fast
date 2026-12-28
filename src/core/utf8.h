#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace hail_hydra {

// UTF-8 <-> UTF-16 (Windows native) conversions. Invalid input is replaced
// with U+FFFD (lossy), matching Python's decode("utf-8", "replace") where used.
std::wstring utf8_to_wide(std::string_view text);
std::string wide_to_utf8(std::wstring_view text);
std::string utf8_lossy(std::string_view bytes);

std::filesystem::path path_from_utf8(std::string_view text);
std::string path_to_utf8(const std::filesystem::path& path);

// Reads a whole file as bytes (throws std::runtime_error on failure).
std::string read_file_bytes(const std::filesystem::path& path);

// Reads a UTF-8 text file and strips a leading UTF-8 BOM if present
// (Python "utf-8-sig"). Throws std::runtime_error on failure.
std::string read_text_file(const std::filesystem::path& path);

// Atomic write: write to a temp file in the same directory, then replace the
// target with MoveFileExW. Retries the replace on sharing/permission errors
// with Python-compatible delays (0.1 * (attempt + 1), up to 5 attempts).
// Throws std::runtime_error if the replace still fails.
void write_bytes_atomic(const std::filesystem::path& path,
                        std::string_view bytes,
                        std::string_view tmp_prefix);

// Ensures parent directories exist (like Path.mkdir(parents=True, exist_ok=True)).
void ensure_parent_dir(const std::filesystem::path& path);

// Current local time formatted with strftime; default "%Y-%m-%d %H:%M:%S".
std::string local_time_string(const char* fmt = "%Y-%m-%d %H:%M:%S");

}  // namespace hail_hydra
