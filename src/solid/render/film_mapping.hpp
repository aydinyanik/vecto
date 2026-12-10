#pragma once

namespace vecto::solid {
// Film-normalized coordinates in [0,1]^2 to artboard pixels.
struct FilmMapping final {
  double xx{1}, xy{}, x0{}, yx{}, yy{1}, y0{};
  friend bool operator==(const FilmMapping&, const FilmMapping&) = default;
};
}  // namespace vecto::solid
