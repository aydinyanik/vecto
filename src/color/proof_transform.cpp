#include "vecto/color/proof_transform.hpp"

#include <cstdio>
#include <exception>
#include <list>
#include <mutex>
#include <utility>

namespace vecto::color {
namespace {
constexpr std::size_t kCacheCapacity = 4;

float signed_cbrt(float value) { return std::cbrt(value); }

ProofLutResult build(const ProofSetupRequest& request, const icc::TransformRequest& transform_request) {
  const auto& printer = *request.printer;
  const auto name = printer.info.description.empty() ? "sha256 " + printer.info.sha256.substr(0, 12)
                                                     : printer.info.description;
  if (!printer.info.proof_target)
    return {nullptr, "Proof profile '" + name + "' is unsupported: " + printer.info.proof_unsupported_reason};
  std::shared_ptr<const icc::Transform> transform;
  try {
    transform = icc::shared_transform_cache().get(transform_request);
  } catch (const std::exception& error) {
    return {nullptr, "Proof profile '" + name + "' could not be compiled: " + error.what()};
  }
  constexpr auto size = ProofLut::kSize;
  std::vector<Pixel> nodes;
  nodes.reserve(size * size * size);
  for (std::size_t b = 0; b < size; ++b)
    for (std::size_t g = 0; g < size; ++g)
      for (std::size_t r = 0; r < size; ++r)
        nodes.push_back({ProofLut::node(r), ProofLut::node(g), ProofLut::node(b), 1.0F});
  std::vector<std::uint8_t> flags(nodes.size());
  auto proofed = nodes;
  try {
    transform->gamut_check(nodes, flags);
    transform->apply(proofed);
  } catch (const std::exception& error) {
    return {nullptr, "Proof profile '" + name + "' could not be sampled: " + error.what()};
  }
  auto lut = std::make_shared<ProofLut>();
  lut->profile_sha256 = printer.info.sha256;
  lut->description = name;
  lut->key = transform->key();
  lut->texels.resize(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i)
    lut->texels[i] = {signed_cbrt(proofed[i][0]), signed_cbrt(proofed[i][1]), signed_cbrt(proofed[i][2]),
                      static_cast<float>(flags[i])};
  // Qualification: cell centers of an 8^3 sub-grid and a neutral ramp, inside the
  // working unit cube where print proofs are judged, against the direct CMM proof.
  std::vector<Pixel> samples;
  for (int r = 0; r < 8; ++r)
    for (int g = 0; g < 8; ++g)
      for (int b = 0; b < 8; ++b) {
        const auto at = [](int i) { const float u = (i + 0.5F) / 8.0F; return u * u * u; };
        samples.push_back({at(r), at(g), at(b), 1.0F});
      }
  for (int i = 0; i <= 64; ++i) {
    const float u = static_cast<float>(i) / 64.0F;
    samples.push_back({u * u * u, u * u * u, u * u * u, 1.0F});
  }
  auto reference = samples;
  transform->apply(reference);
  double error = 0.0;
  for (std::size_t i = 0; i < samples.size(); ++i) {
    const auto modeled = lut->apply(samples[i]);
    for (std::size_t c = 0; c < 3; ++c) {
      const double delta = ProofLut::encoded_error(modeled[c], reference[i][c]);
      if (!(delta <= error)) error = std::isfinite(delta) ? delta : 1.0;
    }
  }
  lut->reference_error = error;
  if (!(error <= kProofLutTolerance)) {
    char measured[32];
    std::snprintf(measured, sizeof measured, "%.2g", error);
    return {nullptr, "Proof profile '" + name + "' is not reproduced by the proof LUT (error " + measured + ")"};
  }
  return {std::move(lut), {}};
}
}  // namespace

ProofLutResult compile_proof_lut(const ProofSetupRequest& request) {
  if (!request.printer) return {nullptr, "No proof profile is chosen"};
  icc::TransformRequest transform_request;
  transform_request.intent = request.intent;
  transform_request.proof = {request.printer, request.simulate_paper, request.simulate_ink};
  const auto key = transform_request.key();
  static std::mutex mutex;
  static std::list<std::pair<std::string, ProofLutResult>> cache;  // Front: most recent.
  {
    std::lock_guard lock(mutex);
    for (auto it = cache.begin(); it != cache.end(); ++it)
      if (it->first == key) {
        cache.splice(cache.begin(), cache, it);
        return cache.front().second;
      }
  }
  auto result = build(request, transform_request);
  std::lock_guard lock(mutex);
  cache.emplace_front(key, result);
  if (cache.size() > kCacheCapacity) cache.pop_back();
  return result;
}

}  // namespace vecto::color
