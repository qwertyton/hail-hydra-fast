#pragma once

#include "core/json_util.h"

#include <filesystem>

namespace hail_hydra {

// Mirrors bot/state.py field names, order and defaults exactly.
Json default_state();

// Loads state.json (UTF-8 BOM ok); missing/corrupt -> defaults merged with
// known keys only. done_ids / trial_entered_ids are forced to arrays.
Json load_state(const std::filesystem::path& path = {});

// Merges state over defaults, stamps updated_at, writes atomically.
Json save_state(const Json& state, const std::filesystem::path& path = {});

// load -> merge changes -> save (Python update_state(path=None, **changes)).
Json update_state(const Json& changes, const std::filesystem::path& path = {});

}  // namespace hail_hydra
