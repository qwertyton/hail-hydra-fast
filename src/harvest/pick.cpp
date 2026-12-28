#include "harvest/pick.h"

#include "cli/roi_picker.h"
#include "core/config.h"
#include "core/imgio.h"
#include "core/utf8.h"
#include "device/mumu_device.h"
#include "harvest/paths.h"
#include "harvest/settings.h"

#include <opencv2/core/mat.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <optional>
#include <sstream>

namespace hail_hydra {

namespace {

void print_pick_usage(std::FILE* out) {
  std::fprintf(out,
               "usage: hail-hydra harvest-pick [-h] [--instance INSTANCE] [--source SOURCE]\n"
               "                               [--roi ROI] name\n");
}

void print_pick_help() {
  print_pick_usage(stdout);
  std::printf(
      "\n"
      "แคป/ครอป template ของโหมด Harvest\n"
      "\n"
      "positional arguments:\n"
      "  name                  ชื่อ template ใต้ modes/harvest/templates เช่น nav/start_collect\n"
      "\n"
      "options:\n"
      "  -h, --help            show this help message and exit\n"
      "  --instance INSTANCE   MuMu instance (default ตาม harvest config)\n"
      "  --source SOURCE       อ่านจากไฟล์ภาพแทนการแคปจาก MuMu\n"
      "  --roi ROI             x y w h (ไม่ใส่ = เปิดหน้าต่างเลือกกรอบ)\n");
}

bool parse_int_text(const std::string& text, int* out) {
  const char* ws = " \t\r\n\v\f";
  const size_t first = text.find_first_not_of(ws);
  if (first == std::string::npos) return false;
  const size_t last = text.find_last_not_of(ws);
  const std::string s = text.substr(first, last - first + 1);
  size_t idx = 0;
  try {
    const long long v = std::stoll(s, &idx);
    if (idx != s.size()) return false;
    *out = static_cast<int>(std::max<long long>(
        std::numeric_limits<int>::min(), std::min<long long>(std::numeric_limits<int>::max(), v)));
    return true;
  } catch (...) {
    return false;
  }
}

bool parse_roi_text(const std::string& text, RoiRect* out, std::string* error) {
  std::string normalized = text;
  std::replace(normalized.begin(), normalized.end(), ',', ' ');
  std::istringstream iss(normalized);
  std::vector<std::string> parts;
  std::string tok;
  while (iss >> tok) parts.push_back(tok);
  if (parts.size() != 4) {
    if (error) *error = "--roi ต้องเป็น x y w h (4 ตัวเลข)";
    return false;
  }
  int values[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; ++i) {
    errno = 0;
    char* end = nullptr;
    const double d = std::strtod(parts[static_cast<size_t>(i)].c_str(), &end);
    if (end == parts[static_cast<size_t>(i)].c_str() || *end != '\0' || !std::isfinite(d)) {
      if (error) *error = "--roi ต้องเป็น x y w h (4 ตัวเลข)";
      return false;
    }
    values[i] = static_cast<int>(d);  // Python int(float(p))
  }
  out->x = values[0];
  out->y = values[1];
  out->w = values[2];
  out->h = values[3];
  return true;
}

std::string ensure_png_suffix(const std::string& name) {
  // Python: if not Path(name).suffix: name += ".png"
  const std::filesystem::path p = path_from_utf8(name);
  const std::string filename = path_to_utf8(p.filename());
  const size_t dot = filename.rfind('.');
  const bool has_suffix = dot != std::string::npos && dot != 0 && dot + 1 < filename.size();
  return has_suffix ? name : name + ".png";
}

}  // namespace

int harvest_pick_main(const std::vector<std::string>& argv) {
  for (const auto& tok : argv) {
    if (tok == "-h" || tok == "--help") {
      print_pick_help();
      return 0;
    }
  }

  auto fail = [](const std::string& message) {
    print_pick_usage(stderr);
    std::fprintf(stderr, "hail-hydra harvest-pick: error: %s\n", message.c_str());
    return 2;
  };

  std::optional<std::string> name;
  std::optional<int> instance;
  std::optional<std::string> source;
  std::optional<std::string> roi_text;

  for (size_t i = 0; i < argv.size(); ++i) {
    const std::string& tok = argv[i];
    if (tok.rfind("--", 0) == 0) {
      std::string key = tok;
      std::string inline_value;
      bool has_inline = false;
      const size_t eq = tok.find('=');
      if (eq != std::string::npos) {
        key = tok.substr(0, eq);
        inline_value = tok.substr(eq + 1);
        has_inline = true;
      }
      if (key != "--instance" && key != "--source" && key != "--roi") {
        return fail("unrecognized arguments: " + tok);
      }
      std::string value;
      if (has_inline) {
        value = inline_value;
      } else {
        if (i + 1 >= argv.size()) return fail("argument " + key + ": expected one argument");
        value = argv[++i];
      }
      if (key == "--instance") {
        int parsed = 0;
        if (!parse_int_text(value, &parsed)) {
          return fail("argument --instance: invalid int value: '" + value + "'");
        }
        instance = parsed;
      } else if (key == "--source") {
        source = value;
      } else {
        roi_text = value;
      }
    } else if (tok.size() > 1 && tok[0] == '-') {
      return fail("unrecognized arguments: " + tok);
    } else {
      if (name) return fail("unrecognized arguments: " + tok);
      name = tok;
    }
  }
  if (!name) return fail("the following arguments are required: name");

  const HarvestPaths paths = default_paths();
  paths.ensure_dirs();
  const HarvestConfig hcfg = load_config(paths.config());

  cv::Mat img;
  if (source) {
    const auto loaded = imread_unicode(path_from_utf8(*source), cv::IMREAD_COLOR);
    if (!loaded) {
      std::printf("อ่านภาพไม่ได้: %s\n", source->c_str());
      return 1;
    }
    img = *loaded;
  } else {
    Config cfg = Config::load();
    if (instance) {
      cfg.instance = *instance;
    } else {
      cfg.instance = hcfg.instance;
    }
    MumuDevice dev(cfg);
    dev.connect(15.0);
    img = dev.screenshot();
  }

  RoiRect roi;
  if (roi_text) {
    std::string roi_error;
    if (!parse_roi_text(*roi_text, &roi, &roi_error)) {
      std::fprintf(stderr, "❌ %s\n", roi_error.c_str());
      return 1;
    }
  } else {
    std::string picker_error;
    const auto picked = pick_roi_interactive(img, &picker_error);
    if (!picked) {
      if (!picker_error.empty()) {
        std::fprintf(stderr, "❌ %s\n", picker_error.c_str());
        return 1;
      }
      roi = RoiRect{};
    } else {
      roi = *picked;
    }
  }

  if (roi.w <= 2 || roi.h <= 2) {
    std::printf("ไม่ได้เลือกกรอบ\n");
    return 1;
  }

  const int iw = img.cols;
  const int ih = img.rows;
  const int x = std::max(0, std::min(roi.x, iw - 1));
  const int y = std::max(0, std::min(roi.y, ih - 1));
  const int w = std::min(roi.w, iw - x);
  const int h = std::min(roi.h, ih - y);
  const cv::Mat crop = img(cv::Rect(x, y, w, h)).clone();

  std::filesystem::path out = path_from_utf8(ensure_png_suffix(*name));
  if (!out.is_absolute()) out = paths.templates() / out;
  if (!imwrite_unicode(out, crop)) {
    std::printf("บันทึกไม่สำเร็จ: %s\n", path_to_utf8(out).c_str());
    return 1;
  }
  std::printf("บันทึก harvest template '%s' ขนาด %dx%d -> %s\n",
              path_to_utf8(out.filename()).c_str(), w, h, path_to_utf8(out).c_str());
  std::printf("  จุดคลิกกลางโดยประมาณ (%d, %d) ของภาพต้นทาง\n", x + w / 2, y + h / 2);
  return 0;
}

}  // namespace hail_hydra
