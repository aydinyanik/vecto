#include "vecto/color/display_transform.hpp"

#include <cstdio>
#include <exception>
#include <list>
#include <mutex>
#include <utility>

namespace vecto::color {
namespace {
constexpr std::size_t kCacheCapacity = 4;

float clip(float value) { return value > 0.0F ? std::min(value, 1.0F) : 0.0F; }

std::string describe(const icc::Profile& profile) {
  return profile.info.description.empty() ? "sha256 " + profile.info.sha256.substr(0, 12)
                                          : profile.info.description;
}

DisplayTransformResult build(const std::shared_ptr<const icc::Profile>& profile) {
  if (!profile) return {nullptr, "No monitor profile"};
  const auto& info = profile->info;
  if (info.color_model != icc::ColorModel::rgb || !info.rgb_destination)
    return {nullptr, "Monitor profile '" + describe(*profile) + "' is not an RGB destination" +
                         (info.unsupported_reason.empty() ? std::string() : ": " + info.unsupported_reason)};
  // The model is the matrix/TRC route's own math; a LUT (B2A) wins over matrix/TRC
  // in the CMM and has no qualified extension outside its table domain.
  if (!info.matrix_trc || info.lut_from_pcs)
    return {nullptr, "Monitor profile '" + describe(*profile) +
                         "' uses LUT (B2A) tables; LUT-based display profiles are not presented yet"};
  std::shared_ptr<const icc::Transform> transform;
  try {
    transform = icc::shared_transform_cache().get({.source{}, .destination{profile}, .proof{}});
  } catch (const std::exception& error) {
    return {nullptr, "Monitor profile '" + describe(*profile) + "' could not be compiled: " + error.what()};
  }
  auto model = std::make_shared<DisplayTransform>();
  model->profile_sha256 = info.sha256;
  model->description = describe(*profile);
  constexpr auto size = DisplayTransform::kCurveSize;
  // Per-channel neutral curve: working grays map to display-linear grays under the
  // model's normalization, so these samples are the display's inverse tone curves.
  std::vector<Pixel> neutral(size);
  for (std::size_t i = 0; i < size; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(size - 1);
    const auto linear = static_cast<float>(u * u * u);
    neutral[i] = {linear, linear, linear, 1.0F};
  }
  transform->apply(neutral);
  model->curve.resize(size);
  for (std::size_t i = 0; i < size; ++i)
    for (std::size_t c = 0; c < 3; ++c) model->curve[i][c] = clip(neutral[i][c]);
  for (std::size_t c = 0; c < 3; ++c)
    if (!(neutral.back()[c] > neutral.front()[c] + 0.5F))
      return {nullptr, "Monitor profile '" + model->description + "' has no increasing neutral tone curve"};
  // Matrix rows: least squares of each channel's display-linear response (its
  // neutral curve inverted) over a 9^3 working grid. Samples near black and the
  // display clip are skipped, where tabulated curves quantize most steeply.
  std::vector<Pixel> fit;
  for (int r = 0; r <= 8; ++r)
    for (int g = 0; g <= 8; ++g)
      for (int b = 0; b <= 8; ++b) fit.push_back({r / 8.0F, g / 8.0F, b / 8.0F, 1.0F});
  auto response = fit;
  transform->apply(response);
  for (std::size_t c = 0; c < 3; ++c) {
    std::array<double, 9> a{};
    std::array<double, 3> y{};
    std::size_t used = 0;
    for (std::size_t i = 0; i < fit.size(); ++i) {
      const float out = response[i][c];
      if (!(out > 0.05F && out < 0.95F)) continue;
      const double linear = model->decode(c, out);
      for (std::size_t j = 0; j < 3; ++j) {
        for (std::size_t k = 0; k < 3; ++k) a[j * 3 + k] += double(fit[i][j]) * fit[i][k];
        y[j] += double(fit[i][j]) * linear;
      }
      ++used;
    }
    const auto det = [](const std::array<double, 9>& m) {
      return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
             m[2] * (m[3] * m[7] - m[4] * m[6]);
    };
    const double d = det(a);
    if (used < 12 || !(std::abs(d) > 1e-9))
      return {nullptr, "Monitor profile '" + model->description + "' maps working colors outside its range"};
    for (std::size_t j = 0; j < 3; ++j) {  // Cramer's rule.
      auto column = a;
      for (std::size_t k = 0; k < 3; ++k) column[k * 3 + j] = y[k];
      model->to_display[c * 3 + j] = static_cast<float>(det(column) / d);
    }
  }
  // Qualification against the CMM over the working unit cube plus a dense neutral
  // ramp, compared after the display clip. Outside the cube LittleCMS clamps
  // tabulated curves, so the unbounded matrix extension (wide-gamut and above-one
  // working values) is the matrix/TRC route's analytic math, checked by tests.
  std::vector<Pixel> samples;
  constexpr int steps = 11;
  for (int r = 0; r < steps; ++r)
    for (int g = 0; g < steps; ++g)
      for (int b = 0; b < steps; ++b) {
        const auto at = [](int i) { return static_cast<float>(i) / (steps - 1); };
        samples.push_back({at(r), at(g), at(b), 1.0F});
      }
  for (int i = 0; i <= 256; ++i) {
    const float u = static_cast<float>(i) / 256.0F, linear = u * u * u;
    samples.push_back({linear, linear, linear, 1.0F});
  }
  auto reference = samples;
  transform->apply(reference);
  double error = 0.0;
  for (std::size_t i = 0; i < samples.size(); ++i) {
    const auto modeled = model->apply(samples[i]);
    for (std::size_t c = 0; c < 3; ++c) {
      const double delta = model->error(c, modeled[c], clip(reference[i][c]));
      if (!(delta <= error)) error = std::isfinite(delta) ? delta : 1.0;
    }
  }
  model->reference_error = error;
  if (!(error <= kDisplayTransformTolerance)) {
    char measured[32];
    std::snprintf(measured, sizeof measured, "%.2g", error);
    return {nullptr, "Monitor profile '" + model->description +
                         "' is not reproduced by the qualified matrix/curve presentation model (error " +
                         measured + ")"};
  }
  return {std::move(model), {}};
}
}  // namespace

DisplayTransformResult compile_display_transform(const std::shared_ptr<const icc::Profile>& profile) {
  static std::mutex mutex;
  static std::list<std::pair<std::string, DisplayTransformResult>> cache;  // Front: most recent.
  const auto key = profile ? profile->info.sha256 : std::string();
  {
    std::lock_guard lock(mutex);
    for (auto it = cache.begin(); it != cache.end(); ++it)
      if (it->first == key) {
        cache.splice(cache.begin(), cache, it);
        return cache.front().second;
      }
  }
  auto result = build(profile);
  std::lock_guard lock(mutex);
  cache.emplace_front(key, result);
  if (cache.size() > kCacheCapacity) cache.pop_back();
  return result;
}

}  // namespace vecto::color
