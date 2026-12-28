#include "harvest/items.h"

#include <cstdio>
#include <unordered_map>

namespace hail_hydra {

namespace {

std::string two_digits(int index) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%02d", index);
  return buf;
}

std::vector<HarvestCategory> build_categories() {
  HarvestCategory collect;
  collect.key = "collect";
  collect.label = "รวบรวม";
  collect.groups = {
      HarvestGroup{"herb", "สมุนไพร", "herb", 7},
      HarvestGroup{"veg", "ผัก", "veg", 7},
  };

  HarvestCategory fishing;
  fishing.key = "fishing";
  fishing.label = "ตกปลา";
  fishing.groups = {
      HarvestGroup{"meat", "Meat", "meat", 7},
  };

  HarvestCategory mining;
  mining.key = "mining";
  mining.label = "ขุดแร่";
  mining.groups = {
      HarvestGroup{"ore", "แร่ดิบ", "ore", 5},
  };

  return {collect, fishing, mining};
}

std::vector<HarvestItem> build_items(const std::vector<HarvestCategory>& cats) {
  std::vector<HarvestItem> out;
  for (const auto& cat : cats) {
    for (const auto& group : cat.groups) {
      for (int index = 1; index <= group.count; ++index) {
        const std::string name = group.prefix + "_" + two_digits(index);
        HarvestItem item;
        item.id = cat.key + "/" + name;
        item.name = name;
        item.category = cat.key;
        item.category_label = cat.label;
        item.group = group.key;
        item.group_label = group.label;
        item.index = index;
        item.icon_rel = cat.key + "/" + name + ".png";
        item.template_name = "items/" + cat.key + "/" + name;
        item.label = cat.label + " · " + group.label + " #" + std::to_string(index);
        out.push_back(std::move(item));
      }
    }
  }
  return out;
}

}  // namespace

const std::vector<HarvestCategory>& harvest_categories() {
  static const std::vector<HarvestCategory> cats = build_categories();
  return cats;
}

const std::vector<HarvestItem>& harvest_items() {
  static const std::vector<HarvestItem> items = build_items(harvest_categories());
  return items;
}

const HarvestCategory* harvest_category_by_key(const std::string& key) {
  for (const auto& cat : harvest_categories()) {
    if (cat.key == key) return &cat;
  }
  return nullptr;
}

const HarvestItem* get_item(const std::optional<std::string>& item_id) {
  if (!item_id || item_id->empty()) return nullptr;
  static const std::unordered_map<std::string, const HarvestItem*> by_id = [] {
    std::unordered_map<std::string, const HarvestItem*> map;
    for (const auto& item : harvest_items()) map.emplace(item.id, &item);
    return map;
  }();
  auto it = by_id.find(*item_id);
  return it == by_id.end() ? nullptr : it->second;
}

std::vector<const HarvestItem*> items_for_category(const std::string& category) {
  std::vector<const HarvestItem*> out;
  for (const auto& item : harvest_items()) {
    if (item.category == category) out.push_back(&item);
  }
  return out;
}

}  // namespace hail_hydra
