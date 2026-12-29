#include "device/win_process.h"

#include "core/utf8.h"

#include <windows.h>

#include <thread>

namespace hail_hydra {

namespace {

bool needs_quotes(const std::wstring& arg) {
  if (arg.empty()) return true;
  for (const wchar_t c : arg) {
    if (c == L' ' || c == L'\t' || c == L'"') return true;
  }
  return false;
}

std::wstring quote_arg(const std::wstring& arg) {
  if (!needs_quotes(arg)) return arg;
  std::wstring out;
  out.push_back(L'"');
  size_t backslashes = 0;
  for (const wchar_t c : arg) {
    if (c == L'\\') {
      ++backslashes;
    } else if (c == L'"') {
      out.append(backslashes * 2 + 1, L'\\');
      out.push_back(L'"');
      backslashes = 0;
    } else {
      out.append(backslashes, L'\\');
      backslashes = 0;
      out.push_back(c);
    }
  }
  out.append(backslashes * 2, L'\\');
  out.push_back(L'"');
  return out;
}

void read_pipe_all(HANDLE pipe, std::string* out) {
  char buf[8192];
  DWORD n = 0;
  while (ReadFile(pipe, buf, sizeof(buf), &n, nullptr) && n > 0) {
    out->append(buf, n);
  }
}

}  // namespace

std::wstring build_command_line(const std::wstring& argv0, const std::vector<std::wstring>& args) {
  std::wstring cmd = quote_arg(argv0);
  for (const auto& a : args) {
    cmd.push_back(L' ');
    cmd += quote_arg(a);
  }
  return cmd;
}

ProcessResult run_process(const std::filesystem::path& exe,
                          const std::vector<std::string>& args,
                          double timeout_sec,
                          std::size_t reserve_stdout) {
  ProcessResult result;
  if (reserve_stdout > 0) result.stdout_data.reserve(reserve_stdout);

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE out_read = nullptr;
  HANDLE out_write = nullptr;
  HANDLE err_read = nullptr;
  HANDLE err_write = nullptr;
  if (!CreatePipe(&out_read, &out_write, &sa, 0) || !CreatePipe(&err_read, &err_write, &sa, 0)) {
    if (out_read) CloseHandle(out_read);
    if (out_write) CloseHandle(out_write);
    if (err_read) CloseHandle(err_read);
    if (err_write) CloseHandle(err_write);
    throw std::runtime_error("cannot create stdio pipes");
  }
  SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0);

  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

  std::vector<std::wstring> wide_args;
  wide_args.reserve(args.size());
  for (const auto& a : args) wide_args.push_back(utf8_to_wide(a));
  std::wstring cmdline = build_command_line(exe.wstring(), wide_args);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = out_write;
  si.hStdError = err_write;
  si.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : GetStdHandle(STD_INPUT_HANDLE);

  PROCESS_INFORMATION pi{};
  std::wstring application = exe.wstring();
  const BOOL created = CreateProcessW(application.c_str(), cmdline.data(), nullptr, nullptr, TRUE,
                                      CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  const DWORD create_error = created ? 0 : GetLastError();
  CloseHandle(out_write);
  CloseHandle(err_write);
  if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!created) {
    CloseHandle(out_read);
    CloseHandle(err_read);
    throw std::runtime_error("cannot start process: " + path_to_utf8(exe) + " (win32 error " +
                             std::to_string(create_error) + ")");
  }

  std::thread out_reader(read_pipe_all, out_read, &result.stdout_data);
  std::thread err_reader(read_pipe_all, err_read, &result.stderr_data);

  const DWORD timeout_ms =
      timeout_sec <= 0.0 ? INFINITE : static_cast<DWORD>(timeout_sec * 1000.0 + 0.5);
  const DWORD wait = WaitForSingleObject(pi.hProcess, timeout_ms);
  if (wait == WAIT_TIMEOUT) {
    result.timed_out = true;
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, INFINITE);
  }
  DWORD exit_code = 0;
  GetExitCodeProcess(pi.hProcess, &exit_code);
  result.exit_code = exit_code;

  // Closing our read ends after the process exits ensures reader threads end
  // even if something inherited the write end.
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  out_reader.join();
  err_reader.join();
  CloseHandle(out_read);
  CloseHandle(err_read);
  return result;
}

}  // namespace hail_hydra
