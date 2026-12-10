#pragma once

// Plain value types shared by Vecto and the game runtime. They stay in namespace
// vecto::core: Vecto declares them forward (`struct Point;`) in many headers, and
// include/vecto/core/document_value_types.hpp includes this header.

namespace vecto::core {

struct Point final {
  double x{}, y{};
  friend bool operator==(Point, Point) = default;
};

struct Rect final {
  double x{}, y{}, width{}, height{};
  friend bool operator==(Rect, Rect) = default;
  [[nodiscard]] bool empty() const noexcept { return width <= 0.0 || height <= 0.0; }
};

struct AffineTransform final {
  double a{1.0}, b{}, c{}, d{1.0}, tx{}, ty{};
  friend bool operator==(const AffineTransform&, const AffineTransform&) = default;
};

}  // namespace vecto::core
