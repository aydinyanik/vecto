#pragma once
#include "lottie_internal.hpp"
#include <map>
#include <memory>

namespace vecto::application {
// Branch-scoped selective reconversion: the fitted conversion work of one analysis,
// recorded per top-level artboard branch. A later analysis with the same output
// settings reuses the work of every branch that no source change since `revision`
// reached, directly or through the evaluator's dependency edges. Serialization
// always runs over the whole scene, so a selective result equals a full one.
struct LottieReuse final {
  struct Settings final {
    core::Uuid artboard, root;
    LottieQuality quality{};
    LottieAssetDelivery delivery{};
    double fps{}, source_fps{}, scale{};
    std::int32_t start{}, end{};
    std::uint32_t width{}, height{};
    friend bool operator==(const Settings&, const Settings&) = default;
  };
  // Membership and the recipe's per-row choices inside one top-level branch.
  struct Branch final {
    std::vector<std::string> members;
    std::map<std::string,int> density;
    std::vector<std::string> excluded;
    friend bool operator==(const Branch&, const Branch&) = default;
  };
  // One animated deformation fit (lottie_deformation.cpp), with the evaluated inputs it
  // was fitted from and the sample counts it charged to the shared budget.
  struct Deformed final {
    std::shared_ptr<const core::CanonicalPath> source;
    core::AffineTransform world;
    std::vector<core::Uuid> chain;
    std::shared_ptr<const core::CanonicalPath> path;
    core::AffineTransform host;
    lottie_detail::ShapeData shape;
    std::uint64_t geometry_samples{}, probe_samples{};
    double spatial_error{}, temporal_error{};
  };
  // One event-sampled Boolean result (lottie_topology.cpp) and its evaluations.
  struct Topology final {
    std::shared_ptr<const core::CanonicalPath> source;
    core::AffineTransform world;
    std::vector<std::pair<double,double>> events;
    std::vector<lottie_detail::TopologySpan> spans;
    double worst{};
    std::string reason;
    std::uint64_t samples{};
  };
  // One static effect raster (lottie_appearance.cpp): its requested bind-pose region,
  // recipe density and item count, and the rendered pixels unless they were too large
  // to keep (kReusableRasterPixels).
  struct Raster final {
    core::Rect rect;
    int density{1};
    std::size_t items{};
    std::shared_ptr<const LottieRaster> pixels;
  };
  // One sampled Cloner/Packing occurrence (lottie_instances.cpp) on the shared grid
  // `occurrence_frames`: the item as first sampled and its per-frame state.
  struct Occurrence final {
    core::DrawItem copy;
    std::vector<core::AffineTransform> matrices;
    std::vector<double> coverage;
    std::vector<char> present;
  };
  // Located gradient order/route/spread/space events (lottie_events.cpp) of one paint
  // and the ramp-state probes they charged.
  struct GradientEvents final {
    std::vector<std::pair<double,double>> events;
    std::uint64_t samples{};
  };
  Settings settings;
  std::uint64_t revision{};
  std::unordered_map<std::string,Branch> branches;
  // Fits by owner in scene order.
  std::unordered_map<std::string,std::vector<Deformed>> deformations;
  std::unordered_map<std::string,Topology> topology;
  // Rasters by owner in scene order.
  std::unordered_map<std::string,std::vector<Raster>> rasters;
  // Occurrences by driven host in paint order; every sampled host has an entry.
  std::vector<double> occurrence_frames;
  std::vector<bool> occurrence_limits;
  std::unordered_map<std::string,std::vector<Occurrence>> occurrences;
  // Gradient events by paint key (paint_key).
  std::unordered_map<std::string,GradientEvents> gradient_events;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
} // namespace vecto::application

namespace vecto::application::lottie_detail {
// Larger effect rasters render again instead of staying resident (16 bytes per pixel).
inline constexpr std::size_t kReusableRasterPixels = 4 * 1024 * 1024;
// Larger occurrence samplings (57 bytes per occurrence and frame) sample again.
inline constexpr std::size_t kReusableOccurrenceSamples = 1024 * 1024;
struct ReusePlan final {
  // Top-level branches whose work may come from the previous analysis.
  std::unordered_set<std::string> unchanged;
  std::shared_ptr<LottieReuse> record;
  // Why nothing could be reused, when a previous analysis was offered.
  std::string note;
};
// Runs on the unbaked capture before any analysis pass edits its document.
ReusePlan plan_lottie_reuse(const OutputSnapshot&, const LottieReuse::Settings&, const LottieReuse* previous,
    const std::map<std::string,int>& density, const std::set<std::string>& excluded);
// The previous fit of the `ordinal`-th deformed item of `owner`, when its branch is
// unchanged, its evaluated inputs are identical and replaying its samples stays
// within the shared budgets. Null means fit again.
const LottieReuse::Deformed* reusable_deformation(const Planner&, const DrawItem&, const std::vector<Uuid>& chain,
    std::size_t ordinal, std::uint64_t geometry_samples, std::uint64_t probe_samples);
// The previous event fit of a Boolean result in an unchanged branch with an identical
// capture-frame result and placement. The caller checks its sample budget.
const LottieReuse::Topology* reusable_topology(const Planner&, const DrawItem&, const AffineTransform& world);
// The previous pixels of the `ordinal`-th raster of an image's owner in an unchanged
// branch, rendered for the same region, density and number of items.
const LottieReuse::Raster* reusable_raster(const Planner&, const AppearanceImage&, const Rect& rect, int density, std::size_t ordinal);
} // namespace vecto::application::lottie_detail
