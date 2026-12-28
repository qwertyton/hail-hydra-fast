#pragma once

#include <string>
#include <vector>

namespace hail_hydra {

// Port of modes/harvest/pick.py main(argv). Exposed via CLI as
// `hail-hydra harvest-pick NAME [--instance N] [--source PATH] [--roi x y w h]`.
int harvest_pick_main(const std::vector<std::string>& argv);

}  // namespace hail_hydra
