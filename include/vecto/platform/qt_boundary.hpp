#pragma once

#include <string_view>

namespace vecto::platform {

[[nodiscard]] std::string_view qt_runtime_version() noexcept;

}  // namespace vecto::platform
