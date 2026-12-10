#pragma once
#include "vecto/core/lens_flare.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

// Element builders shared by the built-in starter looks (lens_flare_looks.cpp) and
// the preset library seed (lens_flare_preset_library.cpp). Lengths are tuned for a
// 1920x1080 artboard; the Size macro scales them for other formats.
namespace vecto::core {
// A fresh element of a family whose element and ramp stop IDs come from `next_id`, in
// the order make_lens_flare_element draws them (lens_flare.cpp).
[[nodiscard]] LensFlareElement make_lens_flare_element_with(LensFlareElementKind,
                                                            const std::function<Uuid()>& next_id);
} // namespace vecto::core

namespace vecto::core::lens_flare_build {
// Stable IDs for a built-in preset added in LF-5: element, ramp stop and curve point
// IDs derived from the preset's name and a counter (valid v7 UUIDs), so building the
// library draws nothing from the document's ID sequence. The builders take a null
// pointer (fresh IDs, as every earlier look and preset) by default.
class StableIds final {
 public:
  explicit StableIds(std::string_view name) noexcept;
  [[nodiscard]] Uuid next();

 private:
  std::uint64_t hash_{};
  std::uint64_t count_{};
};
[[nodiscard]] Uuid next_id(StableIds* ids);

// Light-motion response (LF-2c): physically motivated Center Distance curves, so a look
// reacts as its light moves. Every curve is exactly flat (1) from 0.36 to 0.56 of the
// half-diagonal.
enum class Response : std::uint8_t { none, core, streak, ghost, edge };

LensFlareElement glow(std::string name, double amount, double core, double halo_radius, double halo,
                      double falloff, Color color, StableIds* ids = nullptr);
LensFlareElement streak(std::string name, double amount, double length, double thickness, double taper,
                        double angle, double stretch, Color color, StableIds* ids = nullptr);
LensFlareElement lens_dirt(std::string name, double amount, double reveal, double contrast, Color tint,
                           StableIds* ids = nullptr);
// The Lens Surface mask a look ships with (Generated source values).
void surface(LensFlarePatch& patch, double dust, double smudges, double fingerprints, double scratches,
             double density, double seed);
LensFlarePatch macros(double intensity, double size, double anamorphic, double ghost_amount, double chromatic);
std::vector<SplineProfilePoint> response_curve(std::initializer_list<std::array<double, 2>> points,
                                               StableIds* ids = nullptr);
std::vector<SplineProfilePoint> response(Response kind, StableIds* ids = nullptr);
// LF-2a kinds: a fresh element of the kind with its name and Amount; the look sets
// the rest of its values after.
LensFlareElement kind(LensFlareElementKind family, std::string name, double amount, Color color,
                      StableIds* ids = nullptr);
LensFlareElement ring(std::string name, double amount, double axis, double radius, double width, double softness,
                      double spread, Color color, StableIds* ids = nullptr);
LensFlareElement hoop(std::string name, double amount, double radius, double arc, Color color,
                      StableIds* ids = nullptr);
LensFlareElement iris(std::string name, double amount, double axis, double radius, Color color,
                      StableIds* ids = nullptr);
LensFlareElement caustic(std::string name, double amount, double axis, double radius, std::int32_t folds,
                         double depth, Color color, StableIds* ids = nullptr);
// LF-5 Textured: the built-in optical texture `texture` (an index into
// lens_flare_optical_texture_names) at Axis Position `axis`, Radius `radius`.
LensFlareElement textured(std::string name, double amount, std::int32_t texture, double axis, double radius,
                          Color color, StableIds* ids = nullptr);
} // namespace vecto::core::lens_flare_build
