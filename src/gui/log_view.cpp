#include "gui/log_view.h"

#include "gui/ui_common.h"

namespace hail_hydra {
namespace gui {

void LogView::draw(const char* id, const std::vector<GuiLogLine>& lines, const ImVec2& size) {
  if (lines.size() != last_count_) {
    last_count_ = lines.size();
    scroll_to_bottom_ = true;
  }
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kSurfaceDark));
  ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
  ImGui::BeginChild(id, size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
  if (lines.empty()) {
    ImGui::TextColored(ui::vec4(ui::kTextDim), "(ยังไม่มี log)");
  } else {
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(lines.size()));
    if (scroll_to_bottom_) {
      clipper.IncludeItemByIndex(static_cast<int>(lines.size()) - 1);
    }
    while (clipper.Step()) {
      for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        const auto& line = lines[static_cast<size_t>(i)];
        ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(log_tag_hex(line.tag)));
        ImGui::TextUnformatted(line.text.c_str());
        ImGui::PopStyleColor();
      }
    }
    if (scroll_to_bottom_) {
      ImGui::SetScrollHereY(1.0f);
      scroll_to_bottom_ = false;
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(2);
}

}  // namespace gui
}  // namespace hail_hydra
