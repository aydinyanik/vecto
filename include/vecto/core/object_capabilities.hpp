#pragma once

namespace vecto::core {
class Document;
struct Uuid;

// Product capabilities, independent of the storage type used for hierarchy identity.
struct ObjectCapabilities final {
  bool geometry_output{};
  bool image_effects{};
  bool physics_settings{};
};

[[nodiscard]] ObjectCapabilities object_capabilities(const Document&, const Uuid&);
} // namespace vecto::core
