#include "gui/app.h"

#include "gui/ui_common.h"
#include "harvest/items.h"

#include <algorithm>
#include <string>
#include <vector>

namespace hail_hydra {
namespace gui {

namespace {

constexpr float kHarvestTile = 38.0f;
constexpr float kHarvestCell = 46.0f;

float harvest_group_height(const HarvestCategory& cat) {
  const ImGuiStyle& st = ImGui::GetStyle();
  float h = st.WindowPadding.y * 2.0f + ImGui::GetTextLineHeight() +
            st.ItemSpacing.y + 4.0f;
  for (const auto& group : cat.groups) {
    int count = 0;
    for (const HarvestItem* item : items_for_category(cat.key)) {
      if (item->group == group.key) ++count;
    }
    const int rows = (count + 3) / 4;
    h += ImGui::GetTextLineHeight() + 4.0f + static_cast<float>(rows) * (kHarvestTile + 5.0f);
  }
  return h + 6.0f;
}

}  // namespace

void GuiApp::draw_harvest_grid() {
  HarvestController& h = core_->harvest();
  harvest_hint_.clear();
  const ImGuiStyle& st = ImGui::GetStyle();
  const float gap = st.ItemSpacing.x;
  const auto& cats = harvest_categories();
  const float avail_w = ImGui::GetContentRegionAvail().x;
  const float col_w = std::max(200.0f, (avail_w - gap * 2.0f) / 3.0f);
  const float tile = kHarvestTile;

  for (size_t ci = 0; ci < cats.size(); ++ci) {
    if (ci > 0) ImGui::SameLine(0.0f, gap);
    const HarvestCategory& cat = cats[ci];
    const std::string child_id = "harvest_cat_" + cat.key;
    const float box_h = harvest_group_height(cat);
    group_begin(child_id.c_str(), cat.label.c_str(), ImVec2(col_w, box_h));
    const auto items = items_for_category(cat.key);
    for (const auto& group : cat.groups) {
      std::vector<const HarvestItem*> group_items;
      for (const HarvestItem* item : items) {
        if (item->group == group.key) group_items.push_back(item);
      }
      const ImVec2 label_size = ImGui::CalcTextSize(group.label.c_str());
      const float inner_w = ImGui::GetContentRegionAvail().x;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                           std::max(0.0f, (inner_w - label_size.x) * 0.5f));
      ImGui::TextColored(ui::vec4(ui::kTextDim), "%s", group.label.c_str());

      const float indent = std::max(0.0f, (inner_w - 4.0f * kHarvestCell) * 0.5f);
      if (indent > 0.0f) ImGui::Indent(indent);
      const std::string table_id = "harvest_grid_" + cat.key + "_" + group.key;
      if (ImGui::BeginTable(table_id.c_str(), 4,
                            ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingFixedFit |
                                ImGuiTableFlags_NoBordersInBody)) {
        for (int c = 0; c < 4; ++c) {
          ImGui::TableSetupColumn("##c", ImGuiTableColumnFlags_WidthFixed, kHarvestCell);
        }
        int col = 0;
        for (const HarvestItem* item : group_items) {
          if (col == 0) ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(col);
          col = (col + 1) % 4;
          const ImVec2 p = ImGui::GetCursorScreenPos();
          ImGui::PushID(item->id.c_str());
          const bool clicked = ImGui::InvisibleButton("##tile", ImVec2(tile, tile));
          const bool hovered = ImGui::IsItemHovered();
          const bool selected = h.selected_item() == item->id;
          ImDrawList* dl = ImGui::GetWindowDrawList();
          const ImVec2 pmin = p;
          const ImVec2 pmax(p.x + tile, p.y + tile);
          const ImU32 bg = selected ? ui::rgba(ui::kHarvestSelectedBg)
                                    : ui::rgba(hovered ? ui::kSurfaceAlt : ui::kBg);
          dl->AddRectFilled(pmin, pmax, bg);
          auto icon_it = harvest_icons_.find(item->id);
          if (icon_it != harvest_icons_.end() && icon_it->second &&
              icon_it->second->valid()) {
            dl->AddImage(icon_it->second->id(), ImVec2(p.x + 2.0f, p.y + 2.0f),
                         ImVec2(p.x + tile - 2.0f, p.y + tile - 2.0f));
          } else {
            dl->AddRectFilled(ImVec2(p.x + 3.0f, p.y + 3.0f),
                              ImVec2(p.x + tile - 3.0f, p.y + tile - 3.0f),
                              ui::rgba(ui::kSurface));
            const ImVec2 ns = ImGui::CalcTextSize(item->name.c_str());
            dl->AddText(ImVec2(p.x + (tile - ns.x) * 0.5f, p.y + (tile - ns.y) * 0.5f),
                        ui::rgba(ui::kTextDim), item->name.c_str());
          }
          dl->AddRect(pmin, pmax,
                      ui::rgba(selected ? ui::kSelectBorder : ui::kBorder), 0.0f, 0,
                      selected ? 2.0f : 1.0f);
          if (hovered) {
            harvest_hint_ =
                item->label + "  (" + item->id + ")  template: " + item->template_name;
          }
          if (clicked) h.select_item(item->id);
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
      if (indent > 0.0f) ImGui::Unindent(indent);
    }
    group_end();
  }
}

void GuiApp::draw_harvest() {
  HarvestController& h = core_->harvest();
  HarvestUiFields& fields = h.fields();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("harvest_root", ImVec2(0.0f, avail.y), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  {
    // ---- controls
    group_begin("harvest_ctl", "ควบคุม Harvest (แยก process / แยก MuMu instance)",
                ImVec2(0.0f, group_height(3, 8.0f)));
    if (colored_button("▶  เริ่ม Harvest", ImVec2(155.0f, 0.0f), h.start_enabled(), ui::kGreen,
                       ui::kGreenActive, "#1f7a30", ui::kGreenOff, "#ffffff")) {
      h.on_start(dialogs_);
    }
    ImGui::SameLine();
    if (colored_button("■  หยุด Harvest", ImVec2(145.0f, 0.0f), h.stop_enabled(), ui::kRed,
                       ui::kRedActive, "#a51e1f", ui::kRedOff, "#ffffff")) {
      h.on_stop();
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("MuMu instance:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(56.0f);
    ui::input_text_string("##harvest_instance", &fields.instance);
    ImGui::SameLine();
    ImGui::TextUnformatted("ADB port:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70.0f);
    ui::input_text_string("##harvest_port", &fields.adb_port);
    ImGui::SameLine();
    const bool cycles = fields.run_mode == "cycles";
    if (ImGui::RadioButton("วนไม่รู้จบ", !cycles)) fields.run_mode = "continuous";
    ImGui::SameLine();
    if (ImGui::RadioButton("จำนวนรอบ", cycles)) fields.run_mode = "cycles";
    ImGui::SameLine();
    ImGui::BeginDisabled(!cycles);
    ImGui::SetNextItemWidth(56.0f);
    ui::input_text_string("##harvest_cycles", &fields.cycles);
    ImGui::EndDisabled();

    // timing fields row
    auto timing_field = [](const char* label, const char* id, std::string& value) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(label);
      ImGui::SameLine();
      ImGui::SetNextItemWidth(58.0f);
      ui::input_text_string(id, &value);
    };
    timing_field("detect_interval", "##h_detect", fields.detect_interval);
    ImGui::SameLine();
    timing_field("start_cooldown", "##h_cooldown", fields.start_cooldown);
    ImGui::SameLine();
    timing_field("item_tap_delay", "##h_tap", fields.item_tap_delay);
    ImGui::SameLine();
    timing_field("nav_delay", "##h_nav", fields.nav_delay);
    ImGui::SameLine();
    timing_field("confirm_delay", "##h_confirm", fields.confirm_delay);
    ImGui::SameLine();
    if (ImGui::Button("บันทึกการตั้งค่า")) h.save_fields(dialogs_);

    // status badge + message
    const BadgeStyle badge = harvest_state_badge(h.status_state());
    const ImVec2 tsize = ImGui::CalcTextSize(badge.label.c_str());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float bw = tsize.x + 24.0f;
    const float bh = tsize.y + 10.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), ui::rgba(badge.bg_hex.c_str()), 2.0f);
    dl->AddText(ImVec2(p.x + 12.0f, p.y + 5.0f), ui::rgba(badge.fg_hex.c_str()),
                badge.label.c_str());
    ImGui::Dummy(ImVec2(bw, bh));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(h.status_message().c_str());
    group_end();

    ImGui::Spacing();
    ImGui::TextUnformatted(h.selected_text().c_str());
    ImGui::Spacing();

    draw_harvest_grid();
    if (!harvest_hint_.empty()) {
      ImGui::Spacing();
      ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
      ImGui::TextUnformatted(harvest_hint_.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::Spacing();

    // ---- harvest log widget
    const float remaining = ImGui::GetContentRegionAvail().y;
    const float log_h = std::max(70.0f, remaining);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kBg));
    ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::BeginChild("harvest_log_group", ImVec2(0.0f, log_h), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::TextColored(ui::vec4(ui::kTextDim), "%s", "Log Harvest (process แยก)");
    ImGui::SameLine();
    const float clear_w = ui::button_width("ล้าง log");
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - clear_w);
    if (ImGui::Button("ล้าง log")) h.clear_log();
    std::vector<GuiLogLine> lines;
    for (const auto& line : tail_lines(h.log_text(), 80)) {
      const DisplayLogLine formatted = format_log_message_line(line);
      lines.push_back(GuiLogLine{formatted.tag, formatted.text});
    }
    const ImVec2 log_avail = ImGui::GetContentRegionAvail();
    harvest_log_view_.draw("##harvest_log", lines,
                           ImVec2(log_avail.x, std::max(20.0f, log_avail.y)));
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

}  // namespace gui
}  // namespace hail_hydra
