#pragma once

#include <cstdio>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace hail_hydra {

enum class LogLevel { Debug, Info, Warning, Error };

const char* log_level_name(LogLevel level);

// Thread-safe file logger with optional console echo and GUI sinks.
// Line format (SPEC.md 3.1): "YYYY-MM-DD HH:MM:SS LEVEL name message".
class Logger {
 public:
  Logger() = default;
  ~Logger();

  Logger(const Logger&) = delete;
  Logger& operator=(const Logger&) = delete;

  // Opens (append) the given log file. Creates parent directories.
  void configure_file(const std::filesystem::path& file, bool echo_console);
  void close_file();

  using Sink = std::function<void(LogLevel, std::string_view)>;
  void add_sink(Sink sink);
  void clear_sinks();

  void log(LogLevel level, std::string_view name, std::string_view message);
  void debug(std::string_view name, std::string_view message) { log(LogLevel::Debug, name, message); }
  void info(std::string_view name, std::string_view message) { log(LogLevel::Info, name, message); }
  void warning(std::string_view name, std::string_view message) { log(LogLevel::Warning, name, message); }
  void error(std::string_view name, std::string_view message) { log(LogLevel::Error, name, message); }

  bool has_file() const;

 private:
  mutable std::mutex mutex_;
  std::FILE* file_ = nullptr;
  bool echo_console_ = false;
  std::vector<Sink> sinks_;
};

// "bot_YYYYMMDD.log" / "harvest_YYYYMMDD.log" inside cfg.logs_path().
std::string daily_log_file_name(std::string_view prefix);

}  // namespace hail_hydra
