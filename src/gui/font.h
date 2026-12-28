#pragma once

#include <imgui.h>

#include <filesystem>
#include <string>

namespace hail_hydra {
namespace gui {

struct FontLoadResult {
  bool loaded = false;
  std::string warning;
  std::filesystem::path path;
};

// Loads Leelawadee UI (LeelawAT.ttf / leelawui.ttf) or tahoma.ttf at the given
// pixel size with Thai + Latin + UI symbol glyph ranges. Falls back to the
// ImGui default font with a non-blocking warning when nothing is found.
FontLoadResult load_gui_font(ImGuiIO& io, float size_px);

}  // namespace gui
}  // namespace hail_hydra
