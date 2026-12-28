#include "gui/font.h"

#include "core/utf8.h"

#include <system_error>

namespace hail_hydra {
namespace gui {

FontLoadResult load_gui_font(ImGuiIO& io, float size_px) {
  FontLoadResult result;
  const char* candidates[] = {
      "C:\\Windows\\Fonts\\LeelawAT.ttf",
      "C:\\Windows\\Fonts\\leelawui.ttf",
      "C:\\Windows\\Fonts\\tahoma.ttf",
  };

  // Thai range already includes basic Latin; add default Latin + the symbols
  // used by the UI (● ▶ ■ ↑ ↓ • — …).
  static ImVector<ImWchar> ranges;
  ranges.clear();
  ImFontGlyphRangesBuilder builder;
  builder.AddRanges(io.Fonts->GetGlyphRangesThai());
  builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
  builder.AddText("●○▶■□↑↓←→•—–…❌✓✔★☆");
  builder.BuildRanges(&ranges);

  // Leelawadee UI has Thai + Latin but not geometric/arrow symbols; merge
  // Tahoma for those codepoints (like the Tk font fallback in Python).
  static const ImWchar symbol_ranges[] = {0x2190, 0x21FF, 0x25A0, 0x25FF, 0};
  for (const char* candidate : candidates) {
    const std::filesystem::path fs_path = std::filesystem::path(utf8_to_wide(candidate));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fs_path, ec)) continue;
    ImFont* font =
        io.Fonts->AddFontFromFileTTF(candidate, size_px, nullptr, ranges.Data);
    if (font != nullptr) {
      result.loaded = true;
      result.path = fs_path;
      const char* symbol_fonts[] = {
          "C:\\Windows\\Fonts\\seguisym.ttf",
          "C:\\Windows\\Fonts\\tahoma.ttf",
      };
      for (const char* symbol_font : symbol_fonts) {
        const std::filesystem::path symbol_path =
            std::filesystem::path(utf8_to_wide(symbol_font));
        if (!std::filesystem::is_regular_file(symbol_path, ec)) continue;
        if (fs_path.filename() == symbol_path.filename()) continue;
        ImFontConfig merge_cfg;
        merge_cfg.MergeMode = true;
        io.Fonts->AddFontFromFileTTF(symbol_font, size_px, &merge_cfg, symbol_ranges);
      }
      return result;
    }
  }
  io.Fonts->AddFontDefault();
  result.loaded = false;
  result.warning =
      "ไม่พบฟอนต์ไทย (Leelawadee UI / Tahoma) — ใช้ฟอนต์เริ่มต้นของ ImGui "
      "(ข้อความไทยอาจแสดงไม่ครบ)";
  return result;
}

}  // namespace gui
}  // namespace hail_hydra
