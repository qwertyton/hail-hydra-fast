#include "core/logging.h"

#include "core/utf8.h"

#include <windows.h>
#include <share.h>

#include <cstdio>
#include <ctime>

namespace hail_hydra {

const char* log_level_name(LogLevel level) {
  switch (level) {
    case LogLevel::Debug:
      return "DEBUG";
    case LogLevel::Info:
      return "INFO";
    case LogLevel::Warning:
      return "WARNING";
    case LogLevel::Error:
      return "ERROR";
  }
  return "INFO";
}

Logger::~Logger() { close_file(); }

void Logger::configure_file(const std::filesystem::path& file, bool echo_console) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (file_ != nullptr) {
    std::fclose(file_);
    file_ = nullptr;
  }
  ensure_parent_dir(file);
  FILE* fh = _wfsopen(file.wstring().c_str(), L"ab", _SH_DENYNO);
  if (fh != nullptr) {
    file_ = fh;
  }
  echo_console_ = echo_console;
}

void Logger::close_file() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (file_ != nullptr) {
    std::fclose(file_);
    file_ = nullptr;
  }
}

void Logger::add_sink(Sink sink) {
  std::lock_guard<std::mutex> lock(mutex_);
  sinks_.push_back(std::move(sink));
}

void Logger::clear_sinks() {
  std::lock_guard<std::mutex> lock(mutex_);
  sinks_.clear();
}

bool Logger::has_file() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return file_ != nullptr;
}

void Logger::log(LogLevel level, std::string_view name, std::string_view message) {
  const std::string line = local_time_string("%Y-%m-%d %H:%M:%S") + " " + log_level_name(level) + " " +
                           std::string(name) + " " + std::string(message);
  std::lock_guard<std::mutex> lock(mutex_);
  if (file_ != nullptr) {
    std::fwrite(line.data(), 1, line.size(), file_);
    std::fputc('\n', file_);
    std::fflush(file_);
  }
  if (echo_console_) {
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
  }
  for (const auto& sink : sinks_) {
    sink(level, line);
  }
}

std::string daily_log_file_name(std::string_view prefix) {
  const std::string date = local_time_string("%Y%m%d");
  return std::string(prefix) + "_" + date + ".log";
}

}  // namespace hail_hydra
