#pragma once

#include "gui/gui_core.h"

#include <imgui.h>

#include <vector>

namespace hail_hydra {
namespace gui {

// Scrollable, coloured log text with auto-follow to the newest line.
class LogView {
 public:
  void draw(const char* id, const std::vector<GuiLogLine>& lines, const ImVec2& size);
  void reset() {
    last_count_ = 0;
    scroll_to_bottom_ = false;
  }

 private:
  size_t last_count_ = 0;
  bool scroll_to_bottom_ = false;
};

}  // namespace gui
}  // namespace hail_hydra
