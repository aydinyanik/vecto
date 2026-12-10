#include "node_graph_image_trace.hpp"

#include "graph_image_program.hpp"
#include "graph_image_sources.hpp"
#include "node_graph_item_modifiers.hpp"

#include "vecto/core/appearance_probe.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/work_pool.hpp"
#include "vecto/geometry/image_trace.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::graph_engine {
namespace {

// The image is read at this many pixels along its longer side, whatever the view: the
// settings' pixel distances refer to it, and zooming never re-traces.
constexpr double kTracePixels = 1024;

// What one Image Trace node showed last, and the images it read most recently with their input
// revisions. Every evaluation that traces (the canvas, its captures, an export) finds the revision
// of an image it draws alike, so evaluations of other frames or settings never thrash each other.
// Evaluations without a renderer only show the last trace.
struct TraceState final {
  struct Input final {
    std::shared_ptr<const DrawItem> item;
    std::uint64_t revision{};
  };
  std::vector<Input> inputs;  // most recent first
  GraphGeometryPtr shown;
};
constexpr std::size_t kTraceInputs = 4;

// A trace finished on the renderer's job.
struct Traced final {
  GraphGeometryPtr geometry;
  std::string error;
};

// Input revisions are unique in the process, so two traces never share a renderer entry.
std::uint64_t next_revision() {
  static std::atomic<std::uint64_t> revisions{0};
  return ++revisions;
}

// Settings that need a new trace of the same pixels (never a new readback).
std::uint64_t settings_key(const ImageTraceIntent& settings) {
  std::uint64_t hash = 1469598103934665603ULL;
  const auto mix = [&](double value) {
    std::uint64_t bits{};
    std::memcpy(&bits, &value, sizeof bits);
    hash = (hash ^ bits) * 1099511628211ULL;
  };
  mix(static_cast<double>(settings.mode));
  mix(settings.ignore_white ? 1.0 : 0.0);
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) mix(static_cast<double>(settings.M));
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
  return hash | 1U;
}

// Runs on the renderer's preparing job: the regions as owner-local members.
std::shared_ptr<const void> trace(const ImagePixels& pixels, const Rect& bounds, const ImageTraceIntent& settings) {
  auto traced = std::make_shared<Traced>();
  if (!pixels.width || !pixels.height || pixels.half_rgba.empty()) {
    traced->error = "Image Trace's image is empty.";
    return traced;
  }
  // Native labels, antialias classes and boundary fitting scratch, as for an Image object.
  const auto working_bytes = std::uint64_t(pixels.width) * pixels.height * 128 + (32ULL << 20);
  const auto scratch = PlaybackCache::instance().reserve(working_bytes);
  if (!scratch) {
    traced->error = "Image Trace working memory exceeds the playback memory budget.";
    return traced;
  }
  geometry::ImageTraceParallel parallel = [](std::size_t count, const auto& task) {
    if (count < 1024) {
      task(0, count);
      return;
    }
    const auto chunks = std::min<std::size_t>(64, (count + 511) / 512);
    parallel_work(chunks, count * 64, [&](std::size_t chunk) {
      task(count * chunk / chunks, count * (chunk + 1) / chunks);
    });
  };
  const auto result = geometry::trace_image(pixels, settings, parallel);
  if (!result.error.empty()) {
    traced->error = result.error;
    return traced;
  }
  const AffineTransform pixel_to_local{bounds.width / pixels.width, 0, 0, bounds.height / pixels.height, bounds.x,
                                       bounds.y};
  auto geometry = std::make_shared<GraphGeometry>();
  const auto count = static_cast<std::uint32_t>(result.regions.size());
  geometry->members.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    const auto& region = result.regions[index];
    if (!region.path) continue;
    DrawItem item;
    item.path = region.path;
    item.world_matrix = pixel_to_local;
    geometry->members.push_back(graph_items::member_of(item, index, count));
  }
  traced->geometry = std::move(geometry);
  return traced;
}

// The pass's context of node `node` in a graph of `owner` (lower graphs spliced in included).
const Context* context_of(const GraphPass& pass, const Uuid& owner, const Uuid& node) {
  const auto found = std::ranges::find_if(pass.contexts, [&](const Context& ctx) {
    return ctx.graph().owner == owner && ctx.node->id == node;
  });
  return found == pass.contexts.end() ? nullptr : &*found;
}

}  // namespace

std::optional<GraphValue> evaluate_graph_image_trace(GraphPass& pass, const Context& ctx,
                                                     const GenerateModifierIntent& intent,
                                                     const AffineTransform& owner_world, std::string& error) {
  const auto& node = *ctx.node;
  const auto owner = ctx.graph().owner;
  const auto source = graph_input(node, 0);
  if (!source) {
    error = "Wire an image into the Image input.";
    return std::nullopt;
  }
  const auto key = "image_trace_graph/" + owner.text() + ':' + node.id.text();
  auto state = std::static_pointer_cast<TraceState>(graph_items::take_cache(key));
  if (!state) state = std::make_shared<TraceState>();
  struct Keep final {
    const std::string& key;
    std::shared_ptr<TraceState>& state;
    ~Keep() { graph_items::return_cache(key, state); }
  } keep{key, state};
  // While a trace runs (or where no renderer traces), the previous result shows.
  const auto shown = [&] {
    return GraphValue{state->shown ? state->shown : GraphGeometryPtr{std::make_shared<const GraphGeometry>()}};
  };

  std::optional<EvaluationWarning> warning;
  auto program = graph_trace_program(pass.document, owner, ctx.graph().tag, node.id, *source,
                                     std::string(graph_input_output(node, 0)), &warning);
  if (!program) {
    error = "Image Trace's graph is unavailable.";
    return std::nullopt;
  }
  // The geometry its Rasterize nodes draw and the Fields its FX nodes read, from this pass.
  GraphTraceSources sources;
  for (auto& member : program->effects) {
    const auto* member_context = context_of(pass, owner, member.effect);
    if (!member_context) continue;
    const auto& member_node = *member_context->node;
    if (member_node.kind == PropertyGraphNodeKind::fx_rasterize && graph_input(member_node, 0)) {
      const auto value = pass_input(pass, *member_context, 0);
      const auto* geometry = value ? std::get_if<GraphGeometryPtr>(&*value) : nullptr;
      if (geometry && *geometry) sources.rasterized.insert_or_assign(graph_rasterize_key(owner, member.effect), *geometry);
      continue;
    }
    member.graph_fields.clear();
    for (std::size_t port = kFxGraphMaxInputs; port < member_node.inputs.size(); ++port) {
      if (!graph_input(member_node, port)) continue;
      if (!fx_graph_parameter(member_node, port).empty()) {
        error = "Image Trace reads FX settings as set: values wired into the FX before it are not traced yet.";
        return std::nullopt;
      }
      const auto field = graph_fx_field_socket(member_node, port);
      if (field.empty()) continue;
      const auto value = pass_input(pass, *member_context, port);
      const auto* wired = value ? std::get_if<GraphFieldPtr>(&*value) : nullptr;
      if (wired && *wired) member.graph_fields.emplace_back(std::string(field), *wired);
    }
  }
  sources.objects = [&](const Uuid& object, std::string& problem) { return pass.resources.items(object, problem); };
  const auto* board = pass.document.owning_artboard(owner);
  auto item = make_graph_trace_item(pass.document, owner, board ? board->id : Uuid{}, owner_world, std::move(*program),
                                    sources, error);
  if (!item) return std::nullopt;

  const auto& render = pass.cache.rendered_images;
  if (!render) {
    // Without a renderer the pass cannot know the current trace: its frame is never final
    // (a background cache must not keep it).
    pass.result.pending = true;
    return shown();
  }
  // A new input revision only for an image not drawn recently.
  auto drawn = std::make_shared<const DrawItem>(std::move(*item));
  auto input = std::ranges::find_if(state->inputs, [&](const TraceState::Input& known) {
    return same_graph_trace_item(*known.item, *drawn);
  });
  TraceState::Input current{drawn, 0};
  if (input != state->inputs.end()) {
    current.revision = input->revision;
    state->inputs.erase(input);
  } else {
    current.revision = next_revision();
  }
  if (state->inputs.size() >= kTraceInputs) state->inputs.pop_back();
  state->inputs.insert(state->inputs.begin(), current);
  RenderedImageRequest request;
  request.document = pass.document.id();
  request.revision = current.revision;
  // One image per input revision, whatever quality the evaluation runs at: the canvas's
  // Interactive, Preview and Final passes and an export share the same trace.
  request.quality = EvaluationQuality::final;
  const auto frame = drawn->local_bounds;
  request.scale = kTracePixels / std::max(frame.width, frame.height);
  const auto settings = intent.image_trace;
  request.process = [settings](const ImagePixels& pixels, const Rect& bounds) { return trace(pixels, bounds, settings); };
  request.process_key = settings_key(settings);
  request.source = std::move(drawn);
  const auto result = render(request);
  if (result.pending) {
    pass.result.pending = true;
    return shown();
  }
  const auto* traced = static_cast<const Traced*>(result.processed.get());
  if (!traced) {
    // A render that failed (GPU or memory pressure) may succeed later: the frame is not final.
    pass.result.pending = true;
    error = result.warning.value_or("Image Trace could not read its image.");
    return std::nullopt;
  }
  if (!traced->error.empty()) {
    error = traced->error;
    return std::nullopt;
  }
  state->shown = traced->geometry;
  return GraphValue{traced->geometry};
}

}  // namespace vecto::core::graph_engine
