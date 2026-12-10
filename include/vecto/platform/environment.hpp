#pragma once

#include <cstdlib>
#include <optional>
#include <string>

namespace vecto::platform {

// True when the environment variable `name` is set. Diagnostics switches use this;
// MSVC deprecates std::getenv, so Windows asks getenv_s for the value's size.
[[nodiscard]] inline bool environment_set(const char* name) noexcept {
#if defined(_WIN32)
  std::size_t size{};
  return getenv_s(&size, nullptr, 0, name) == 0 && size > 0;
#else
  return std::getenv(name) != nullptr;
#endif
}

// The value of the environment variable `name`, or none when it is not set.
[[nodiscard]] inline std::optional<std::string> environment_value(const char* name) {
#if defined(_WIN32)
  std::size_t size{};
  if (getenv_s(&size, nullptr, 0, name) != 0 || size == 0) return std::nullopt;
  std::string value(size, '\0');
  if (getenv_s(&size, value.data(), value.size(), name) != 0) return std::nullopt;
  value.resize(size > 0 ? size - 1 : 0);  // size counts the terminating null
  return value;
#else
  const char* value = std::getenv(name);
  return value ? std::optional<std::string>(value) : std::nullopt;
#endif
}

}  // namespace vecto::platform
