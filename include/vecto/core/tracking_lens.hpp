#pragma once
// Known lens calibration of a Motion Tracker's footage (TRACK-002; TRACK-004; spec 11.2, 11.4, 12.1, 12.2).
//
// Optical function: the shared lens equation of lens_model.hpp (the one used by the solver, analysis,
// overlays, consumers, the native camera and the Corner Pin render), about the principal point c with
// focal length f in source pixels:
//   x = P^-1 (ideal - c),  raw = c + P d(x),  d = B(F(x)) (lens_model.hpp; P = f for a circular lens).
// The default model is the versioned Brown–Conrady equation with k1..k3 and tangential p1/p2; the
// native fisheye equidistant / equisolid projections carry the same Brown terms on top.
// "Ideal" pixels are the undistorted image of the same camera (same f and c), so an ideal plane
// is a homography there. Stored measurements stay raw (distorted) source pixels (spec 12.1); the
// analysis estimates in the ideal domain and maps results back through this function.
// The calibration is a structural analysis input, not animatable: one physical lens per shot;
// changing it makes results tracked under another calibration "older than lens edit".
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/lens_model.hpp"
#include "vecto/core/tracking_surface.hpp"
#include <cstdint>
#include <optional>
#include <vector>

namespace vecto::core {
inline constexpr double kTrackingLensFocalMin = 1;
inline constexpr double kTrackingLensFocalMax = 1000000;
inline constexpr double kTrackingLensCoefficientLimit = kLensRadialLimit; // |k1|, |k2|, |k3| (|p1|, |p2|: kLensTangentialLimit)
inline constexpr double kTrackingLensAspectMin = .01, kTrackingLensAspectMax = 100, kTrackingLensSkewLimit = 100;
// The normalisation is x = P^-1 (p - c), P = focal [[a, s], [s, (1 + s^2) / a]] (symmetric, det
// focal^2), a = sqrt(aspect) sqrt(1 + skew^2), s = skew: aspect 1 / skew 0 is the circular lens
// above. A footage lens is circular in its own square source pixels (a Motion Tracker's lens keeps
// aspect 1 and skew 0); a lens carried into another space through a non-similarity affine map
// (a Corner Pin under non-uniformly scaled artwork, review M9) is exact with that space's P.
struct TrackingLens final {
  bool known{};       // false: no calibration (the footage is treated as ideal)
  double focal{1000}; // source px
  Point center{};     // principal point, source px
  double k1{}, k2{};
  double aspect{1}, skew{};
  LensModelKind model{LensModelKind::brown_conrady};
  double k3{}, p1{}, p2{};
  [[nodiscard]] LensTerms terms() const noexcept { return {k1, k2, k3, p1, p2}; }
  void set_terms(const LensTerms& t) noexcept { k1 = t.k1; k2 = t.k2; k3 = t.k3; p1 = t.p1; p2 = t.p2; }
  friend bool operator==(const TrackingLens&, const TrackingLens&) = default;
};
// A lens carried through the linear part of an affine map (`ex`, `ey`: the images of one focal
// length along each source axis): centre and the radial terms as given, P = sqrt(M M^T) of M = [ex ey]
// (radial terms commute with rotations and reflections); the tangential vector (p2, p1) turns with
// the orthogonal factor P^-1 M. None for a singular map.
[[nodiscard]] std::optional<TrackingLens> tracking_lens_through(const TrackingLens&, Point center, Point ex, Point ey) noexcept;
// A known calibration that is not the pinhole lens (otherwise every mapping is the identity).
[[nodiscard]] bool tracking_lens_active(const TrackingLens&) noexcept;
// Finite values in their limits, the principal point within one frame size of a width x height
// source, and an invertible mapping over the whole frame (every frame corner inside the domain;
// positions beyond it, e.g. far off-frame surface corners, are unusable under this lens).
[[nodiscard]] bool valid_tracking_lens(const TrackingLens&, double width, double height) noexcept;
// The calibration a new "Known" lens starts from: focal = the long side, centre of the frame.
[[nodiscard]] TrackingLens default_tracking_lens(double width, double height) noexcept;
[[nodiscard]] Point tracking_lens_distort(const TrackingLens&, Point ideal) noexcept;
// None outside the monotone branch connected to the principal point.
[[nodiscard]] std::optional<Point> tracking_lens_undistort(const TrackingLens&, Point raw) noexcept;
// The ideal normalised radius |x| where the invertible domain ends (lens_ideal_limit; infinity: everywhere).
[[nodiscard]] double tracking_lens_ideal_limit(const TrackingLens&) noexcept;
// 0 for an inactive lens; equal calibrations give equal digests.
[[nodiscard]] std::uint64_t tracking_lens_digest(const TrackingLens&) noexcept;

// Surfaces under a lens: the stored corners are raw; the plane is the homography of their ideal
// images, and every interior point maps back through the lens (curved in raw pixels). With an
// inactive lens each function equals its lens-free counterpart in tracking_surface.hpp.
[[nodiscard]] std::optional<SurfaceQuad> surface_ideal_quad(const SurfaceQuad& raw, const TrackingLens&) noexcept;
[[nodiscard]] std::optional<Point> surface_point(const SurfaceQuad& raw, Point uv, const TrackingLens&) noexcept;
[[nodiscard]] std::optional<Point> surface_uv(const SurfaceQuad& raw, Point source, const TrackingLens&) noexcept;
[[nodiscard]] Point surface_centre(const SurfaceQuad& raw, const TrackingLens&) noexcept;
// The ideal quad must be usable (convex, clockwise, near the frame) and every corner invertible.
[[nodiscard]] bool surface_quad_usable(const SurfaceQuad& raw, double width, double height, const TrackingLens&) noexcept;
// The interior grid lines as polylines (each straight segment in the ideal domain sampled
// `segments` times when the lens is active; two points otherwise).
[[nodiscard]] std::vector<std::vector<Point>> surface_grid_curves(const SurfaceQuad& raw, int divisions,
    const TrackingLens&, int segments = 16);
// A UV polygon in raw source px; with an active lens each edge is sampled `segments` times.
[[nodiscard]] std::vector<Point> surface_polygon_source(const SurfaceQuad& raw, const std::vector<Point>& uv,
    const TrackingLens&, int segments = 8);
} // namespace vecto::core
