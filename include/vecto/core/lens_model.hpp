#pragma once
// The one optical equation of a calibrated lens (TRACK-004; motion-tracking.md 11.4, 12.2). The camera
// solver (as Ceres jets), tracking analysis and overlays (tracking_lens.hpp), the native camera's lens
// (camera_lens.hpp) and the Lens Distortion effect's CPU mapping (lens_distortion_mapping.cpp) all
// evaluate these templates; the GPU programs (renderer skia_lens_optics.cpp) are proven equal by the
// parity checks of vecto.tracking.calibration.
//
// Coordinates are focal-normalised: an ideal (pinhole) image point is x = (ideal_px - c) / f with the
// principal point c and the focal length f in the same square pixels. The raw (lens-distorted) point
// is raw_px = c + f d with d = B(F(x)):
//   F, the projection (model identity, versioned):
//     brown-conrady-1        F(x) = x                          (rectilinear)
//     fisheye-equidistant-1  F(x) = x theta / |x|              theta = atan |x|, the ray's angle off axis
//     fisheye-equisolid-1    F(x) = x 2 sin(theta / 2) / |x|
//   B, the Brown–Conrady terms on y = F(x), rho^2 = y.y:
//     B(y) = y (1 + k1 rho^2 + k2 rho^4 + k3 rho^6)
//          + (2 p1 y.x y.y + p2 (rho^2 + 2 y.x^2),  p1 (rho^2 + 2 y.y^2) + 2 p2 y.x y.y)
//     (the tangential convention of the common calibration toolkits).
// Normalisation and physical sensor scale are fixed by f and c; nothing here knows millimetres.
//
// Invertible domain (explicit): the ideal disc |x| < lens_ideal_limit() on which the map is regular
// (positive Jacobian) and radially monotone. A fisheye model's ideal plane covers rays up to 90 degrees
// off axis only (a rectilinear intermediate); wider coverage is out of the supported domain.
//
// The templates below also compile as CUDA device code (the path tracer's distorted primary rays,
// solid/render/ray_camera.hpp): one inverse, lens_undistort_normalised, serves lens_undistort's doubles
// and the tracer's floats on both of its devices.
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#if defined(__CUDACC__)
#define VECTO_LENS_FN __host__ __device__ inline
#else
#define VECTO_LENS_FN inline
#endif

namespace vecto::core {
enum class LensModelKind : std::uint8_t { brown_conrady, fisheye_equidistant, fisheye_equisolid };
// Persistent identities (the trailing number is the equation's version; a changed equation gets a new one).
inline constexpr std::array<std::string_view, 3> kLensModelIds{"brown-conrady-1", "fisheye-equidistant-1", "fisheye-equisolid-1"};
inline constexpr std::array<std::string_view, 3> kLensModelLabels{"Brown–Conrady", "Fisheye Equidistant", "Fisheye Equisolid"};
[[nodiscard]] constexpr std::string_view lens_model_id(LensModelKind model) noexcept {
  const auto i = static_cast<std::size_t>(model);
  return i < kLensModelIds.size() ? kLensModelIds[i] : std::string_view{};
}
[[nodiscard]] constexpr std::optional<LensModelKind> lens_model_of_id(std::string_view id) noexcept {
  for (std::size_t i = 0; i < kLensModelIds.size(); ++i) if (kLensModelIds[i] == id) return static_cast<LensModelKind>(i);
  return std::nullopt;
}
[[nodiscard]] constexpr bool lens_model_fisheye(LensModelKind model) noexcept { return model != LensModelKind::brown_conrady; }

// Brown–Conrady coefficients (focal-normalised). All zero with brown-conrady-1 is the pinhole lens.
struct LensTerms final {
  double k1{}, k2{}, k3{}, p1{}, p2{};
  friend bool operator==(const LensTerms&, const LensTerms&) = default;
};
inline constexpr double kLensRadialLimit = 2;      // |k1|, |k2|, |k3|
inline constexpr double kLensTangentialLimit = .5; // |p1|, |p2|

// F: the projection of an ideal normalised point (x, y) to (u, v). Templated over the scalar (double,
// Ceres jets: the unqualified maths functions resolve by argument-dependent lookup).
template <class T>
VECTO_LENS_FN void lens_project(LensModelKind model, const T& x, const T& y, T& u, T& v) {
  if (model == LensModelKind::brown_conrady) { u = x; v = y; return; }
  using std::atan; using std::sin; using std::sqrt;
  const T r2 = x * x + y * y;
  T s;
  if (r2 < T(1e-12)) {
    // theta / r and 2 sin(theta / 2) / r about the axis (theta = atan r): exact to O(r^4).
    s = model == LensModelKind::fisheye_equidistant ? T(1) - r2 / T(3) : T(1) - T(.375) * r2;
  } else {
    const T r = sqrt(r2), theta = atan(r);
    s = model == LensModelKind::fisheye_equidistant ? theta / r : T(2) * sin(theta / T(2)) / r;
  }
  u = x * s; v = y * s;
}
// B: the Brown–Conrady terms on a projected point (x, y).
template <class T>
VECTO_LENS_FN void lens_brown_conrady(const T& k1, const T& k2, const T& k3, const T& p1, const T& p2, const T& x, const T& y, T& u, T& v) {
  const T r2 = x * x + y * y;
  const T radial_scale = T(1) + r2 * (k1 + r2 * (k2 + r2 * k3));
  u = x * radial_scale + T(2) * p1 * x * y + p2 * (r2 + T(2) * x * x);
  v = y * radial_scale + p1 * (r2 + T(2) * y * y) + T(2) * p2 * x * y;
}
// d = B(F(x)): the whole equation (focal-normalised ideal -> raw).
template <class T>
VECTO_LENS_FN void lens_distort_normalised(LensModelKind model, const T& k1, const T& k2, const T& k3, const T& p1, const T& p2,
                                           const T& x, const T& y, T& u, T& v) {
  T px, py;
  lens_project(model, x, y, px, py);
  lens_brown_conrady(k1, k2, k3, p1, p2, px, py, u, v);
}
// The equation with its Jacobian (row-major d(u, v) / d(x, y)), for a floating-point scalar.
template <class T>
VECTO_LENS_FN void lens_distort_jacobian(LensModelKind model, const T& k1, const T& k2, const T& k3, const T& p1, const T& p2,
                                         const T& x, const T& y, T& u, T& v, T (&jacobian)[4]) {
  // F and its Jacobian g I + h x x^T (g = s, h = s'(r) / r).
  T px = x, py = y, g = T(1), h = T(0);
  if (model != LensModelKind::brown_conrady) {
    using std::atan; using std::cos; using std::sin; using std::sqrt;
    const bool solid = model == LensModelKind::fisheye_equisolid;
    const T r2 = x * x + y * y;
    if (r2 < T(1e-12)) { g = solid ? T(1) - T(.375) * r2 : T(1) - r2 / T(3); h = solid ? T(-.75) : T(-2.) / T(3); }
    else {
      const T r = sqrt(r2), theta = atan(r);
      g = (solid ? T(2) * sin(theta / T(2)) : theta) / r;
      h = ((solid ? cos(theta / T(2)) : T(1)) / (T(1) + r2) - g) / r2;
    }
    px = x * g; py = y * g;
  }
  lens_brown_conrady(k1, k2, k3, p1, p2, px, py, u, v);
  const T v2 = px * px + py * py;
  const T radial = T(1) + v2 * (k1 + v2 * (k2 + v2 * k3));
  const T d = T(2) * (k1 + v2 * (T(2) * k2 + T(3) * v2 * k3));
  const T a = radial + d * px * px + T(2) * p1 * py + T(6) * p2 * px;
  const T b = d * px * py + T(2) * p1 * px + T(2) * p2 * py;
  const T c = radial + d * py * py + T(6) * p1 * py + T(2) * p2 * px;
  const T fx = g + h * x * x, fy = g + h * y * y, fxy = h * x * y;
  jacobian[0] = a * fx + b * fxy; jacobian[1] = a * fxy + b * fy; jacobian[2] = b * fx + c * fxy; jacobian[3] = b * fxy + c * fy;
}

// Helpers of the inverse (floating-point scalars only).
template <class T>
VECTO_LENS_FN bool lens_finite(const T& value) { return value - value == T(0); }
// The careful std::hypot for doubles (lens_undistort's results); floats (the path tracer, on the CPU and
// in CUDA) take the plain root: their normalised radii are far from overflow and underflow.
template <class T>
VECTO_LENS_FN T lens_hypot(const T& a, const T& b) {
#if !defined(__CUDA_ARCH__)
  if constexpr (sizeof(T) >= sizeof(double)) {
    return std::hypot(a, b);
  } else {
    using std::sqrt;
    return sqrt(a * a + b * b);
  }
#else
  using std::sqrt;
  return sqrt(a * a + b * b);
#endif
}
// The radial branch rho R(rho^2) and its derivative 1 + 3 k1 u + 5 k2 u^2 + 7 k3 u^3 (u = rho^2).
template <class T>
VECTO_LENS_FN T lens_radial_raw(const T& k1, const T& k2, const T& k3, const T& rho) {
  const T u = rho * rho;
  return rho * (T(1) + u * (k1 + u * (k2 + u * k3)));
}
template <class T>
VECTO_LENS_FN T lens_radial_slope(const T& k1, const T& k2, const T& k3, const T& rho) {
  const T u = rho * rho;
  return T(1) + u * (T(3) * k1 + u * (T(5) * k2 + u * T(7) * k3));
}
// The ideal radius r of a projected radius rho; false at and past a fisheye's 90-degree rays.
template <class T>
VECTO_LENS_FN bool lens_projection_radius(LensModelKind model, const T& rho, T& r) {
  if (model == LensModelKind::brown_conrady) { r = rho; return true; }
  using std::asin; using std::tan;
  const T half = rho / T(2);
  const T theta = model == LensModelKind::fisheye_equidistant ? rho : T(2) * asin(half < T(1) ? half : T(1));
  if (!(theta < T(1.5707963267948966))) return false;
  r = tan(theta);
  return true;
}
// The inverse of d = B(F(x)) for a floating-point scalar: (x, y), the ideal normalised point of the raw
// normalised point (u, v). Newton on the monotone radial branch, safeguarded by bisection, then (with
// tangential terms) damped Newton on the whole equation from the radial estimate. `rho_max`: the radial
// domain's end (lens_radial_domain; infinite when unbounded); `limit`: lens_ideal_limit. False outside the
// domain. Tolerances follow the scalar's precision (doubles: lens_undistort; floats: the path tracer).
template <class T>
VECTO_LENS_FN bool lens_undistort_normalised(LensModelKind model, const T& k1, const T& k2, const T& k3, const T& p1, const T& p2,
                                             const T& u, const T& v, const T& rho_max, const T& limit, T& x, T& y) {
  constexpr bool wide = sizeof(T) >= sizeof(double);
  x = y = T(0);
  const T target = lens_hypot(u, v);
  if (target == T(0)) return true;
  const T scale = target > T(1) ? target : T(1);
  const bool radial_only = p1 == T(0) && p2 == T(0), bounded = lens_finite(rho_max);
  if (!bounded || target < lens_radial_raw(k1, k2, k3, rho_max)) {
    T low = T(0), high = rho_max;
    if (!bounded) { high = scale; while (lens_radial_raw(k1, k2, k3, high) < target && high < T(1e6)) high *= T(2); }
    T rho = target < high ? target : high;
    for (int iteration = 0; iteration < 60; ++iteration) {
      const T value = lens_radial_raw(k1, k2, k3, rho) - target;
      if ((value < T(0) ? -value : value) <= (wide ? T(1e-15) : T(3e-7)) * scale) break;
      (value < T(0) ? low : high) = rho;
      const T slope = lens_radial_slope(k1, k2, k3, rho);
      T next = slope > T(0) ? rho - value / slope : T(.5) * (low + high);
      if (!(next > low && next < high)) next = T(.5) * (low + high);
      if (next == rho) break;
      rho = next;
    }
    T r{};
    if (!lens_projection_radius(model, rho, r) || !lens_finite(r)) return false;
    x = u * r / target; y = v * r / target;
  } else if (radial_only) {
    return false;
  } else {
    T r{};
    if (!lens_projection_radius(model, rho_max, r) || !lens_finite(r)) return false;
    r = T(.9) * r;
    x = u * r / target; y = v * r / target;
  }
  if (!radial_only) {
    const T tolerance = (wide ? T(1e-14) : T(1e-6)) * scale;
    bool converged = false;
    T su{}, sv{}, j[4]{};
    for (int iteration = 0; iteration < 50; ++iteration) {
      lens_distort_jacobian(model, k1, k2, k3, p1, p2, x, y, su, sv, j);
      const T ex = su - u, ey = sv - v, residual = lens_hypot(ex, ey);
      if (residual <= tolerance) { converged = true; break; }
      const T d = j[0] * j[3] - j[1] * j[2];
      if (!(d > T(1e-12))) return false;
      T dx = (j[3] * ex - j[1] * ey) / d, dy = (-j[2] * ex + j[0] * ey) / d;
      bool accepted = false;
      for (int backtrack = 0; backtrack < 30; ++backtrack) {
        T nu{}, nv{};
        lens_distort_normalised(model, k1, k2, k3, p1, p2, T(x - dx), T(y - dy), nu, nv);
        if (lens_hypot(T(nu - u), T(nv - v)) < residual) { x -= dx; y -= dy; accepted = true; break; }
        dx *= T(.5); dy *= T(.5);
      }
      if (!accepted) { converged = residual <= (wide ? T(1e-10) : T(1e-5)) * scale; break; }
    }
    if (!converged) return false;
    lens_distort_jacobian(model, k1, k2, k3, p1, p2, x, y, su, sv, j);
    if (!(j[0] * j[3] - j[1] * j[2] > T(0))) return false;
  }
  return lens_hypot(x, y) < limit;
}

// The equation in doubles, with its Jacobian (row-major d(u, v) / d(x, y)).
struct LensSample final {
  double u{}, v{};
  std::array<double, 4> jacobian{1, 0, 0, 1};
};
[[nodiscard]] LensSample lens_sample(LensModelKind, const LensTerms&, double x, double y) noexcept;
[[nodiscard]] inline std::array<double, 2> lens_distort(LensModelKind model, const LensTerms& t, double x, double y) noexcept {
  double u{}, v{};
  lens_distort_normalised(model, t.k1, t.k2, t.k3, t.p1, t.p2, x, y, u, v);
  return {u, v};
}
// The identity lens (pinhole): every mapping returns its input.
[[nodiscard]] constexpr bool lens_identity(LensModelKind model, const LensTerms& t) noexcept {
  return model == LensModelKind::brown_conrady && t == LensTerms{};
}
// The ideal normalised radius where the invertible domain ends (infinity: the whole rectilinear plane).
// With tangential terms the radius is found on 64 rays (regular Jacobian and radially increasing),
// computed once per lens and thread (a small cache keyed by the exact terms).
[[nodiscard]] double lens_ideal_limit(LensModelKind, const LensTerms&) noexcept;
// The raw normalised radius the radial branch reaches at its domain's end (the fold or a fisheye's
// 90-degree rays; tangential terms aside); infinity when the raw image is unbounded.
[[nodiscard]] double lens_raw_reach(LensModelKind, const LensTerms&) noexcept;
// The projected radius where the radial domain ends (the fold or a fisheye's 90-degree rays; infinity:
// unbounded): lens_undistort_normalised's `rho_max`.
[[nodiscard]] double lens_radial_domain(LensModelKind, const LensTerms&) noexcept;
// The ideal normalised point of a raw normalised point inside the domain (none outside it).
// `limit`: lens_ideal_limit() when the caller already has it (none: lens_ideal_limit, the same domain).
[[nodiscard]] std::optional<std::array<double, 2>> lens_undistort(LensModelKind, const LensTerms&, double u, double v,
                                                                  std::optional<double> limit = std::nullopt) noexcept;
// Finite coefficients inside their limits and a known model.
[[nodiscard]] bool valid_lens_terms(LensModelKind, const LensTerms&) noexcept;
} // namespace vecto::core
#undef VECTO_LENS_FN
