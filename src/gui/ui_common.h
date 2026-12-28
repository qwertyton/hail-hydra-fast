#pragma once

#include "gui/settings_form.h"

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <string>

namespace hail_hydra {
namespace gui {
namespace ui {

// Palette from gui.py dark theme.
inline constexpr const char* kBg = "#1e1f22";
inline constexpr const char* kSurface = "#26282c";
inline constexpr const char* kSurfaceAlt = "#2b2d31";
inline constexpr const char* kSurfaceDark = "#17181b";
inline constexpr const char* kBorder = "#3a3d43";
inline constexpr const char* kText = "#e6e6e6";
inline constexpr const char* kTextDim = "#9aa0a6";
inline constexpr const char* kTextDisabled = "#6e737b";
inline constexpr const char* kSelectBg = "#2f5d9e";
inline constexpr const char* kBtnBg = "#33363b";
inline constexpr const char* kBtnActive = "#3d4148";
inline constexpr const char* kBtnPressed = "#40444b";
inline constexpr const char* kGreen = "#238636";
inline constexpr const char* kGreenActive = "#2ea043";
inline constexpr const char* kGreenOff = "#2a3b2e";
inline constexpr const char* kRed = "#da3633";
inline constexpr const char* kRedActive = "#b62324";
inline constexpr const char* kRedOff = "#3d2a2b";
inline constexpr const char* kSelectBorder = "#f28c38";
inline constexpr const char* kTableBg = "#232529";
inline constexpr const char* kTableHead = "#2f3237";
inline constexpr const char* kTabSelected = "#34373d";
inline constexpr const char* kTabHovered = "#2d3036";
inline constexpr const char* kPreviewBg = "#202225";
inline constexpr const char* kHarvestSelectedBg = "#3a2a1e";

inline int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return 0;
}

inline int hex_byte(const char* hex, int index) {
  return hex_nibble(hex[1 + index * 2]) * 16 + hex_nibble(hex[2 + index * 2]);
}

inline ImU32 rgba(const char* hex, int alpha = 255) {
  if (hex == nullptr || hex[0] != '#') return IM_COL32(255, 255, 255, alpha);
  return IM_COL32(hex_byte(hex, 0), hex_byte(hex, 1), hex_byte(hex, 2), alpha);
}

inline ImVec4 vec4(const char* hex, float alpha = 1.0f) {
  return ImVec4(hex_byte(hex, 0) / 255.0f, hex_byte(hex, 1) / 255.0f,
                hex_byte(hex, 2) / 255.0f, alpha);
}

// ImGui::InputText bound to std::string (avoids needing imgui_stdlib.cpp).
inline bool input_text_string(const char* label, std::string* value,
                              ImGuiInputTextFlags flags = 0, size_t capacity = 1024) {
  if (capacity > 4096) capacity = 4096;
  if (capacity < 2) capacity = 2;
  char buf[4096];
  const size_t n = std::min(value->size(), capacity - 1);
  if (n > 0) std::memcpy(buf, value->data(), n);
  buf[n] = '\0';
  if (ImGui::InputText(label, buf, capacity, flags)) {
    *value = buf;
    return true;
  }
  return false;
}

inline void text_dim(const std::string& text) {
  ImGui::PushStyleColor(ImGuiCol_Text, vec4(kTextDim));
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopStyleColor();
}

inline void text_dim_wrapped(const std::string& text) {
  ImGui::PushStyleColor(ImGuiCol_Text, vec4(kTextDim));
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

inline float button_width(const char* label) {
  return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

}  // namespace ui
}  // namespace gui
}  // namespace hail_hydra
