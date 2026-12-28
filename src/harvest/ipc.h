#pragma once

#include "core/json_util.h"
#include "harvest/paths.h"

#include <filesystem>
#include <optional>

namespace hail_hydra {

// Port of modes/harvest/ipc.py (file-based IPC between GUI tab and worker).

void atomic_write_json(const std::filesystem::path& path, const Json& data);

std::optional<Json> read_status(const std::filesystem::path& path);
void write_status(const std::filesystem::path& path, const Json& payload);

void request_stop(const HarvestPaths& paths);
void clear_stop(const HarvestPaths& paths);
bool stop_requested(const HarvestPaths& paths);

bool pid_alive(std::optional<int> pid);

std::optional<int> read_pid(const std::filesystem::path& path);
void write_pid(const std::filesystem::path& path, int pid);
void remove_pid(const std::filesystem::path& path, std::optional<int> pid = std::nullopt);

}  // namespace hail_hydra
