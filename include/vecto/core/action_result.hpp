#pragma once

#include <string>

namespace vecto::core {
struct ActionResult final {
  bool ok{};
  std::string message;
};
}  // namespace vecto::core
