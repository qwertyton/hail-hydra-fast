// Minimal fake adb.exe used by tests to exercise MumuDevice's process
// transport and the "auto" socket -> process fallback without a real device.

#include <fcntl.h>
#include <io.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

void append_u32(std::string& out, uint32_t v) {
  char buf[4];
  std::memcpy(buf, &v, 4);
  out.append(buf, 4);
}

void write_raw_screencap() {
  _setmode(_fileno(stdout), _O_BINARY);
  constexpr uint32_t w = 2;
  constexpr uint32_t h = 2;
  std::string raw;
  append_u32(raw, w);
  append_u32(raw, h);
  append_u32(raw, 5);  // BGRA_8888
  append_u32(raw, 0);
  // Four BGRA pixels: (B,G,R,A)
  const unsigned char pixels[16] = {
      10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255, 100, 110, 120, 255};
  raw.append(reinterpret_cast<const char*>(pixels), sizeof(pixels));
  std::fwrite(raw.data(), 1, raw.size(), stdout);
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
  if (args.empty()) return 0;
  for (const auto& a : args) {
    if (a == "start-server") return 0;
  }
  size_t pos = 0;
  if (pos + 1 < args.size() && args[pos] == "-s") pos += 2;
  if (pos >= args.size()) return 0;
  const std::string cmd = args[pos++];
  if (cmd == "devices") {
    std::printf("List of devices attached\n127.0.0.1:12345\tdevice\n");
    return 0;
  }
  if (cmd == "connect") {
    const std::string addr = pos < args.size() ? args[pos] : "";
    std::printf("connected to %s\n", addr.c_str());
    return 0;
  }
  if (cmd == "disconnect") {
    const std::string addr = pos < args.size() ? args[pos] : "";
    std::printf("disconnected %s\n", addr.c_str());
    return 0;
  }
  if (cmd == "shell") {
    std::string command;
    for (size_t i = pos; i < args.size(); ++i) {
      if (!command.empty()) command += " ";
      command += args[i];
    }
    if (command.find("dumpsys window") != std::string::npos) {
      std::printf("  mCurrentFocus=Window{123 u0 fake.game/com.fake.Main}\n");
    } else if (command.find("pm list packages") != std::string::npos) {
      std::printf("package:fake.game\n");
    } else if (command.find("echo hi") != std::string::npos) {
      std::printf("hi\n");
    } else {
      std::printf("ok\n");
    }
    return 0;
  }
  if (cmd == "exec-out" && pos < args.size() && args[pos] == "screencap") {
    if (pos + 1 < args.size() && args[pos + 1] == "-p") {
      // PNG fallback isn't needed by the tests; signal failure.
      std::fprintf(stderr, "fake_adb: png screencap unsupported\n");
      return 1;
    }
    write_raw_screencap();
    return 0;
  }
  std::fprintf(stderr, "fake_adb: unsupported args %s\n", cmd.c_str());
  return 1;
}
