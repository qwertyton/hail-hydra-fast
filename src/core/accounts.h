#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hail_hydra {

// Mirrors bot/accounts.py Account.
struct Account {
  std::string name;
  std::string id;
  std::string password;
  std::string note;
};

// path that was explicitly requested > accounts.txt > accounts.json
std::filesystem::path resolve_accounts_path(const std::filesystem::path& path = {});

std::vector<Account> load_accounts(const std::filesystem::path& path = {});

// Atomic save; txt keeps leading '#' comment lines from the existing file.
std::filesystem::path save_accounts(const std::vector<Account>& accounts,
                                    const std::filesystem::path& path = {});

std::string mask_secret(const std::string& value);

}  // namespace hail_hydra
