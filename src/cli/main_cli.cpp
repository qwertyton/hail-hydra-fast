// hail-hydra.exe — CLI entry point.
// Phase 0 skeleton: prints version/build info. Full CLI port lands in Phase 2.

#include "core/version.h"

#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-V") == 0) {
      std::printf("%s\n", std::string(hail_hydra::version()).c_str());
      return 0;
    }
  }
  std::printf("%s\n", hail_hydra::build_info().c_str());
  std::printf("usage: hail-hydra <command> [options]  (CLI port pending Phase 2)\n");
  return 0;
}
