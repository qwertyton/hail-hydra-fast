#pragma once

#include <optional>
#include <string>
#include <vector>

namespace hail_hydra {

// Port of modes/harvest/items.py (3 categories, 26 items, exact order/labels).
struct HarvestGroup {
  std::string key;
  std::string label;
  std::string prefix;
  int count = 0;
};

struct HarvestCategory {
  std::string key;
  std::string label;
  std::vector<HarvestGroup> groups;
};

struct HarvestItem {
  std::string id;
  std::string name;
  std::string category;
  std::string category_label;
  std::string group;
  std::string group_label;
  int index = 0;
  std::string icon_rel;
  std::string template_name;  // Python key: "template"
  std::string label;
};

const std::vector<HarvestCategory>& harvest_categories();
const std::vector<HarvestItem>& harvest_items();

const HarvestCategory* harvest_category_by_key(const std::string& key);
const HarvestItem* get_item(const std::optional<std::string>& item_id);
std::vector<const HarvestItem*> items_for_category(const std::string& category);

}  // namespace hail_hydra
