#include "camera_solve_codec.hpp"
#include "motion_tracking_codec.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/motion_tracking.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace vecto::core {
namespace {
// Camera solve payload v4 (v2: jackknife lens uncertainty, k2, spatial residual shares; v3: Refine and the
// rolling-shutter / stabilization diagnostics; v4: the lens model and k3, p1, p2): little-endian fixed-width
// fields (camera_solve.hpp field order).
constexpr std::uint64_t kSolveVersion = 5;
struct Out final {
  std::string bytes;
  template <class T> void put(T value) {
    static_assert(std::is_arithmetic_v<T>);
    char b[sizeof(T)]; std::memcpy(b, &value, sizeof(T));
    if constexpr (std::endian::native == std::endian::big) std::reverse(b, b + sizeof(T));
    bytes.append(b, sizeof(T));
  }
  void text(std::string_view value) { put<std::uint64_t>(value.size()); bytes.append(value); }
  void triple(const std::array<double, 3>& v) { for (const double x : v) put(x); }
};
struct In final {
  std::string_view bytes; std::size_t at{};
  template <class T> T get() {
    if (bytes.size() - at < sizeof(T)) throw std::runtime_error("Truncated camera solve");
    char b[sizeof(T)]; std::memcpy(b, bytes.data() + at, sizeof(T)); at += sizeof(T);
    if constexpr (std::endian::native == std::endian::big) std::reverse(b, b + sizeof(T));
    T value; std::memcpy(&value, b, sizeof(T)); return value;
  }
  std::size_t count(std::size_t limit) {
    const auto n = get<std::uint64_t>();
    if (n > limit) throw std::runtime_error("Camera solve allocation limit exceeded");
    return static_cast<std::size_t>(n);
  }
  std::string text(std::size_t limit) {
    const auto n = count(limit);
    if (bytes.size() - at < n) throw std::runtime_error("Truncated camera solve text");
    std::string value(bytes.substr(at, n)); at += n; return value;
  }
  std::array<double, 3> triple() { return {get<double>(), get<double>(), get<double>()}; }
  template <class E> E enumeration(std::uint8_t last) {
    const auto v = get<std::uint8_t>();
    if (v > last) throw std::runtime_error("Unknown camera solve enumeration");
    return static_cast<E>(v);
  }
};
} // namespace

std::string encode_camera_solve(const CameraSolve& s) {
  Out o;
  o.put(kSolveVersion); o.put<std::uint64_t>(s.revision); o.put<std::uint64_t>(s.inputs);
  o.put<std::uint8_t>(std::uint8_t(s.outcome));
  o.put<std::uint8_t>(std::uint8_t(s.settings.mode)); o.put<std::int32_t>(s.settings.features); o.put<std::uint8_t>(s.settings.estimate_distortion);
  o.put<std::uint8_t>(s.lens.known); o.put(s.lens.focal); o.put(s.lens.center.x); o.put(s.lens.center.y); o.put(s.lens.k1); o.put(s.lens.k2);
  o.put<std::uint8_t>(std::uint8_t(s.lens.model)); o.put(s.lens.k3); o.put(s.lens.p1); o.put(s.lens.p2);
  o.put<std::uint8_t>(s.lens_supplied); o.put(s.scene_scale); o.triple(s.scene_origin); o.put<std::int64_t>(s.reference_pts);
  o.put<std::uint64_t>(s.cameras.size());
  for (const auto& c : s.cameras) {
    o.put<std::int64_t>(c.pts); for (const double q : c.rotation) o.put(q);
    o.triple(c.center); o.put(c.error); o.put<std::uint32_t>(c.observations); o.put(c.coverage);
  }
  o.put<std::uint64_t>(s.unsolved.size());
  for (const auto pts : s.unsolved) o.put<std::int64_t>(pts);
  o.put<std::uint64_t>(s.tracks.size());
  for (const auto& t : s.tracks) {
    o.text(t.track.text()); o.put<std::uint8_t>(std::uint8_t(t.state)); o.triple(t.position);
    o.put(t.error); o.put(t.max_error); o.put<std::uint8_t>(t.manual);
    o.put<std::uint64_t>(t.observations.size());
    for (const auto& b : t.observations) {
      o.put<std::uint32_t>(b.camera); o.put(b.error); o.put(b.observed[0]); o.put(b.observed[1]); o.put<std::uint8_t>(b.inlier);
    }
  }
  const auto& d = s.diagnostics;
  for (const double v : {d.rms, d.median, d.p95}) o.put(v);
  for (const auto v : {d.frames, d.solved_frames, d.tracks, d.landmarks, d.erratic, d.rejected}) o.put<std::uint32_t>(v);
  o.put<std::uint64_t>(d.observations); o.put<std::uint64_t>(d.inliers);
  for (const double v : {d.coverage_mean, d.coverage_min, d.angle_median, d.angle_p10, d.parallax, d.focal_sigma, d.k1_sigma, d.k2_sigma,
                         d.focal_k1_correlation, d.centre_inliers, d.edge_inliers, d.centre_rms, d.edge_rms}) o.put(v);
  o.put<std::uint32_t>(d.uncertainty_groups); o.put<std::uint64_t>(d.readmitted);
  o.put<std::uint8_t>(d.focal_released); o.put<std::uint8_t>(d.k1_released); o.put<std::uint8_t>(d.k2_released);
  o.put<std::int32_t>(d.iterations); o.put(d.seconds);
  o.put<std::uint8_t>(d.refined);
  for (const double v : {d.readout, d.readout_sigma, d.readout_share, d.scale_jitter}) o.put(v);
  o.put<std::uint8_t>(d.readout_axis); o.put<std::uint8_t>(d.suspected); o.put<std::int32_t>(d.suspect_first); o.put<std::int32_t>(d.suspect_last);
  o.text(s.message);
  return encode_tracking_blob(std::move(o.bytes));
}

std::optional<std::uint64_t> camera_solve_other_version(std::string_view text) {
  const auto raw = decode_tracking_blob(text);
  In i{raw};
  const auto version = i.get<std::uint64_t>();
  return version == kSolveVersion ? std::nullopt : std::optional{version};
}

std::shared_ptr<const CameraSolve> decode_camera_solve(std::string_view text) {
  const auto raw = decode_tracking_blob(text);
  In i{raw};
  if (i.get<std::uint64_t>() != kSolveVersion) throw std::runtime_error("Unknown camera solve version");
  CameraSolve s;
  s.revision = i.get<std::uint64_t>(); s.inputs = i.get<std::uint64_t>();
  s.outcome = i.enumeration<CameraSolveOutcome>(std::uint8_t(CameraSolveOutcome::ambiguous));
  s.settings.mode = i.enumeration<CameraSolveMode>(std::uint8_t(CameraSolveMode::refine));
  s.settings.features = i.get<std::int32_t>(); s.settings.estimate_distortion = i.get<std::uint8_t>() != 0;
  s.lens.known = i.get<std::uint8_t>() != 0; s.lens.focal = i.get<double>(); s.lens.center.x = i.get<double>();
  s.lens.center.y = i.get<double>(); s.lens.k1 = i.get<double>(); s.lens.k2 = i.get<double>();
  s.lens.model = i.enumeration<LensModelKind>(std::uint8_t(LensModelKind::fisheye_equisolid));
  s.lens.k3 = i.get<double>(); s.lens.p1 = i.get<double>(); s.lens.p2 = i.get<double>();
  s.lens_supplied = i.get<std::uint8_t>() != 0; s.scene_scale = i.get<double>(); s.scene_origin = i.triple();
  s.reference_pts = i.get<std::int64_t>();
  s.cameras.resize(i.count(kCameraSolveCameraLimit));
  for (auto& c : s.cameras) {
    c.pts = i.get<std::int64_t>(); for (auto& q : c.rotation) q = i.get<double>();
    c.center = i.triple(); c.error = i.get<float>(); c.observations = i.get<std::uint32_t>(); c.coverage = i.get<float>();
  }
  s.unsolved.resize(i.count(kCameraSolveCameraLimit));
  for (auto& pts : s.unsolved) pts = i.get<std::int64_t>();
  s.tracks.resize(i.count(kTrackingPointLimit));
  std::size_t observations{};
  for (auto& t : s.tracks) {
    const auto id = i.text(64);
    if (!is_uuid_v7(id)) throw std::runtime_error("Invalid camera solve track id");
    t.track = Uuid{id}; t.state = i.enumeration<SolvedTrackState>(std::uint8_t(SolvedTrackState::unused));
    t.position = i.triple(); t.error = i.get<float>(); t.max_error = i.get<float>(); t.manual = i.get<std::uint8_t>() != 0;
    t.observations.resize(i.count(kCameraSolveObservationLimit - observations));
    observations += t.observations.size();
    for (auto& b : t.observations) {
      b.camera = i.get<std::uint32_t>(); b.error = i.get<float>(); b.observed = {i.get<float>(), i.get<float>()}; b.inlier = i.get<std::uint8_t>() != 0;
    }
  }
  auto& d = s.diagnostics;
  for (double* v : {&d.rms, &d.median, &d.p95}) *v = i.get<double>();
  for (std::uint32_t* v : {&d.frames, &d.solved_frames, &d.tracks, &d.landmarks, &d.erratic, &d.rejected}) *v = i.get<std::uint32_t>();
  d.observations = i.get<std::uint64_t>(); d.inliers = i.get<std::uint64_t>();
  for (double* v : {&d.coverage_mean, &d.coverage_min, &d.angle_median, &d.angle_p10, &d.parallax, &d.focal_sigma, &d.k1_sigma, &d.k2_sigma,
                    &d.focal_k1_correlation, &d.centre_inliers, &d.edge_inliers, &d.centre_rms, &d.edge_rms}) *v = i.get<double>();
  d.uncertainty_groups = i.get<std::uint32_t>(); d.readmitted = i.get<std::uint64_t>();
  d.focal_released = i.get<std::uint8_t>() != 0; d.k1_released = i.get<std::uint8_t>() != 0; d.k2_released = i.get<std::uint8_t>() != 0;
  d.iterations = i.get<std::int32_t>(); d.seconds = i.get<double>();
  d.refined = i.get<std::uint8_t>() != 0;
  for (double* v : {&d.readout, &d.readout_sigma, &d.readout_share, &d.scale_jitter}) *v = i.get<double>();
  d.readout_axis = i.get<std::uint8_t>() != 0; d.suspected = i.get<std::uint8_t>() != 0;
  d.suspect_first = i.get<std::int32_t>(); d.suspect_last = i.get<std::int32_t>();
  s.message = i.text(65536);
  if (i.at != raw.size()) throw std::runtime_error("Trailing camera solve data");
  index_camera_solve(s);
  if (!valid_camera_solve(s)) throw std::runtime_error("Invalid camera solve");
  return make_accounted_camera_solve(std::move(s), true);  // the document's own data: never refused on open
}
} // namespace vecto::core
