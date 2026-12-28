#pragma once

#include <optional>
#include <string>

namespace hail_hydra {
namespace gui {

// Synchronous message-box abstraction mirroring tkinter.messagebox usage in
// gui.py. The GUI implements this with Win32 MessageBoxW; tests use a fake.
class DialogHost {
 public:
  virtual ~DialogHost() = default;
  virtual void error(const std::string& title, const std::string& message) = 0;
  virtual void warning(const std::string& title, const std::string& message) = 0;
  virtual void info(const std::string& title, const std::string& message) = 0;
  virtual bool ask_yes_no(const std::string& title, const std::string& message) = 0;
  // yes -> true, no -> false, cancel/close -> nullopt.
  virtual std::optional<bool> ask_yes_no_cancel(const std::string& title,
                                                const std::string& message) = 0;
};

}  // namespace gui
}  // namespace hail_hydra
