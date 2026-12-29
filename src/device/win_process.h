#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace hail_hydra {

struct ProcessResult {
  bool timed_out = false;
  unsigned long exit_code = 0;
  std::string stdout_data;  // raw bytes (decode UTF-8 with lossy as needed)
  std::string stderr_data;
};

// Runs <exe> with args using CreateProcessW + pipes (CREATE_NO_WINDOW),
// capturing stdout/stderr as binary. On timeout the process is killed.
// Throws std::runtime_error only if the process cannot be started.
ProcessResult run_process(const std::filesystem::path& exe,
                          const std::vector<std::string>& args,
                          double timeout_sec = 30.0,
                          std::size_t reserve_stdout = 0);

// Python subprocess.list2cmdline-compatible quoting.
std::wstring build_command_line(const std::wstring& argv0, const std::vector<std::wstring>& args);

}  // namespace hail_hydra
