#pragma once
// Explicit evaluation context: the inputs one evaluation pass hands to Field, Point Field, Image
// Field and Echo preparation. Preparation reads only this, never thread-local state, so it gives
// the same result on any thread. A context is immutable while in use and borrows its documents,
// resolvers and diagnostics from the code that builds it, which outlives every call it is passed
// to. Prepared samplers keep immutable data only, never the context or its resolvers.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/object_motion.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

class CmykConverter;
class DataTableSnapshot;
class Document;
class PointFieldIndex;
struct CanonicalPath;
struct EvaluatedScene;
struct ImageIntent;
struct ImagePixels;
struct OpticalFlowAnalysisKey;
struct OpticalFlowGrid;
struct DepthAiAnalysisKey;
struct PopulationMembers;
struct SoundAudioData;
struct SoundAudioSource;

// Frame-level preparation warnings (Echo budgets, unavailable sources). Thread-safe; the latest
// report wins, as in a serial walk.
class EvalDiagnostics final {
 public:
  void report(std::string message) {
    const std::scoped_lock lock(mutex_);
    warning_ = std::move(message);
  }
  [[nodiscard]] std::string warning() const {
    const std::scoped_lock lock(mutex_);
    return warning_;
  }

 private:
  mutable std::mutex mutex_;
  std::string warning_;
};

// Node graph geometry captures in progress, innermost first. A capture of a (document, target) pair
// already in progress, including through temporal samples, is a recursive dependency.
struct GraphCaptureChain final {
  const GraphCaptureChain* outer{};
  Uuid document;
  Uuid target;
  [[nodiscard]] static bool recursive(const GraphCaptureChain* chain, const Uuid& document, const Uuid& target) noexcept {
    std::size_t depth{};
    for (; chain; chain = chain->outer, ++depth)
      if (depth >= 32 || (chain->document == document && chain->target == target)) return true;
    return false;
  }
};

// Cloner members whose sources evaluate for one copy, innermost first. `to_source` maps the
// copy's world placement back onto its authored source, so Clone-space Field layers sample
// their Field where the copy is. Identity: the Cloner's shared (Document) source pass.
// `ordinal` is the copy's distribution order before Effectors and `count` the Cloner's copies
// (data-sources.md 9.2); the shared pass reads ordinal 0 of 1.
struct CloneSpaceChain final {
  const CloneSpaceChain* outer{};
  Uuid cloner;
  AffineTransform to_source;
  std::uint32_t ordinal{};
  std::uint32_t count{1};
};
// The member ordinal a Clone-space layer reads (9.2): the innermost copy's for Nearest Clone,
// the flattened `outer x inner count + inner` over every enclosing Cloner for Final Clone.
[[nodiscard]] inline std::uint64_t clone_space_ordinal(const CloneSpaceChain& chain, bool final_clone) noexcept {
  if (!final_clone) return chain.ordinal;
  const auto outer = chain.outer ? clone_space_ordinal(*chain.outer, true) : 0U;
  return outer * chain.count + chain.ordinal;
}
struct CloneMemberSources;

// An Instance whose source subtree is evaluated at the Instance's placement. `source_to_instance`
// maps the source's authored world onto that placement, so a Field inside the source moves with
// the Instance like the rest of its source. Lists are innermost first.
struct InstancePlacement final {
  Uuid source;
  AffineTransform source_to_instance;
  friend bool operator==(const InstancePlacement&, const InstancePlacement&) = default;
};
using InstancePlacements = std::vector<InstancePlacement>;

// The iteration of the nearest enclosing Repeat; Index Fields that count Repeat Iterations
// read it, and read one item outside Repeat. `members`: a Repeat's own Effector stack, whose
// members are its iterations, so those Fields read each member's stable index instead.
struct RepeatIteration final {
  std::uint32_t index{};
  std::uint32_t count{1};
  bool members{};
};

// Which render of a Field's source to capture. Pre-FX leaves out the source's own FX.
struct RenderedSourceRequest final {
  Uuid source;
  Uuid field;
  double frame{};
  bool pre_fx{};
};

struct EvalContext final {
  using Images = std::function<std::shared_ptr<const ImagePixels>(const ImageIntent&)>;
  using Audio = std::function<std::shared_ptr<const SoundAudioData>(const SoundAudioSource&)>;
  // Renders a drawing sheet used as an Image Field source; bounds receive its document-space rect.
  using Drawings = std::function<std::shared_ptr<const ImagePixels>(const Document&, const Uuid&, double, Rect&)>;
  // A Field's source as it renders, for a solve that reads it on the GPU. Null with `error`
  // when it cannot be captured.
  using RenderedSources = std::function<std::shared_ptr<const EvaluatedScene>(
      const Document&, const RenderedSourceRequest&, std::string& error)>;
  // Evaluated Point Field cloud of a point source (true: include path handles).
  using Points = std::function<std::shared_ptr<const PointFieldIndex>(const Uuid&, bool)>;
  using Curves = std::function<std::shared_ptr<const CanonicalPath>(const Uuid&)>;
  // The same branch as separate world-space paths, each keeping its own fill rule.
  using Regions = std::function<std::shared_ptr<const std::vector<std::shared_ptr<const CanonicalPath>>>(const Uuid&)>;
  // Optical Flow Field analysis grid of a video at a source time; null while it is analyzed.
  using OpticalFlow = std::function<std::shared_ptr<const OpticalFlowGrid>(const ImageIntent&, const OpticalFlowAnalysisKey&, double, std::uint8_t)>;
  // Depth (AI) Field pixels of an image or video at a source time; null while it is analyzed.
  using DepthAi = std::function<std::shared_ptr<const ImagePixels>(const ImageIntent&, const DepthAiAnalysisKey&, double)>;
  // Published object motion at `frame` on `sampled` (nullopt: no world transform there).
  using Motion = std::function<std::optional<ObjectMotion>(const Uuid&)>;
  // The same object's world transform at another frame, through the same drivers.
  using MotionPose = std::function<std::optional<AffineTransform>(const Uuid&, double)>;
  // The published members of an object in this pass (population_members.hpp); null when
  // the object publishes none (a plain object) or outside a scene pass.
  using Population = std::function<std::shared_ptr<const PopulationMembers>(const Uuid&)>;

  // Authored intent that Echo history resamples; null when the pass has no history.
  const Document* authored{};
  // The document `frame` applies to. Preparation on another document (a historical or private
  // copy) is untimed unless its caller passes the frame explicitly.
  const Document* sampled{};
  double frame{};
  // A motion probe inside a frame's shutter: that frame (the shutter centre). Track and Stabilize
  // constraints and Track Sample nodes keep its frame identity and move along their tracks' paths
  // to `frame` (motion-tracking.md 12.3); empty outside motion probes.
  std::optional<double> shutter_center;
  Images images;
  Audio audio;
  // Borrowed pinned Data Source tables (data-sources.md 3.2); null reads embedded data.
  const DataTableSnapshot* data_tables{};
  Drawings drawings;
  RenderedSources rendered_sources;
  Points points;
  Curves curves; // Borrowed, walk-local resolver; immutable world-space evaluated contours.
  Regions regions; // Borrowed alongside `curves`, from the same resolver.
  // The walk's evaluation quality, for preparations that refine with it (Curvature Fields).
  EvaluationQuality quality{EvaluationQuality::preview};
  OpticalFlow optical_flow;
  DepthAi depth_ai;
  // Consumers that inverse-sample a raster at output coordinates (FX parameter maps);
  // Accumulated Optical Flow Fields with Map = Auto use their Inverse map for them.
  bool gather_fields{};
  // Borrowed frame resolver; null outside a frame pass and inside the stages producing motion.
  Motion motion;
  MotionPose motion_pose;
  // Borrowed scene resolver, bound while the published scene's FX bind (Lens Flare
  // population lights); null elsewhere.
  Population population;
  const Document* curve_document{};
  // Particle Emitter whose fields are prepared; enables Particle Property Fields.
  std::optional<Uuid> particle_owner;
  EvalDiagnostics* diagnostics{};
  // The evaluated document's CMYK conversion (null: uncalibrated device CMYK).
  std::shared_ptr<const CmykConverter> cmyk;
  // Object Geometry and Raycast captures in progress; nested evaluations inherit both.
  const GraphCaptureChain* geometry_captures{};
  const GraphCaptureChain* raycast_captures{};
  const CloneSpaceChain* clone_space{};
  // Set by the walk for the Cloner it is generating: re-evaluates that Cloner's sources per member.
  const CloneMemberSources* clone_sources{};
  // Set by the walk while it evaluates an Instance's source, and by FX binding for an item drawn
  // for an Instance (DrawItem::instance_placements); null elsewhere.
  std::shared_ptr<const InstancePlacements> instance_placements;
  RepeatIteration repeat;

  [[nodiscard]] bool timed(const Document& document) const noexcept { return authored && sampled == &document; }
  [[nodiscard]] double frame_of(const Document& document) const noexcept { return sampled == &document ? frame : 0.0; }
  void warn(std::string message) const {
    if (diagnostics) diagnostics->report(std::move(message));
  }
  // The same pass with another Point Field resolver (a walk or particle tick that owns the clouds).
  [[nodiscard]] EvalContext with_points(Points resolver, std::optional<Uuid> owner = {}) const {
    auto result = *this;
    result.points = std::move(resolver);
    result.particle_owner = std::move(owner);
    return result;
  }
};

// Points an evaluator's borrowed context slot at `context` for one scope, then restores it.
class EvalContextBinding final {
 public:
  EvalContextBinding(const EvalContext*& slot, const EvalContext& context) noexcept
      : slot_(slot), previous_(std::exchange(slot, &context)) {}
  ~EvalContextBinding() { slot_ = previous_; }
  EvalContextBinding(const EvalContextBinding&) = delete;
  EvalContextBinding& operator=(const EvalContextBinding&) = delete;

 private:
  const EvalContext*& slot_;
  const EvalContext* previous_;
};

}  // namespace vecto::core
