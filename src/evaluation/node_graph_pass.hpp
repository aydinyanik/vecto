#pragma once
// Private to the shared node-graph engine: the state of one evaluate_node_graphs pass and the
// evaluation of its nodes and writers. compile_graph_pass (node_graph_program) fills the slots,
// contexts and writers; pass_write and pass_evaluate evaluate them; node_graph_evaluation.cpp
// publishes the outputs. Values are memoized by dense context/socket slots of the compiled index.
#include "node_graph_context.hpp"
#include "node_graph_field.hpp"
#include "node_graph_loop_runtime.hpp"
#include "node_graph_resources.hpp"
#include "node_graph_write_validation.hpp"
#include "vecto/core/node_graph_coupled_writes.hpp"
#include "vecto/core/node_graph_raycast.hpp"
#include "vecto/core/node_graph_roll.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/tracking_perspective_stabilization.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::core::detail { struct GraphProgramIndex; }

namespace vecto::core::graph_engine {
// Socket values of one pass: a dense entry per wired socket slot and a sparse table for every
// other socket. A loop iteration evaluates against an empty sparse table only and restores the
// outer table afterwards (enter/leave_iteration), as the engine's iteration-local memo always did.
class GraphMemo final {
 public:
  struct Key final { std::uint32_t context{}; std::string socket; };
  struct View final { std::uint32_t context{}; std::string_view socket; };
  struct Hash final {
    using is_transparent = void;
    [[nodiscard]] std::size_t operator()(const View& key) const noexcept {
      return std::hash<std::string_view>{}(key.socket) * 31u + key.context;
    }
    [[nodiscard]] std::size_t operator()(const Key& key) const noexcept { return (*this)(View{key.context, key.socket}); }
  };
  struct Equal final {
    using is_transparent = void;
    template <class A, class B> [[nodiscard]] bool operator()(const A& a, const B& b) const noexcept {
      return a.context == b.context && std::string_view(a.socket) == std::string_view(b.socket);
    }
  };
  using Sparse = std::unordered_map<Key, MemoValue, Hash, Equal>;

  void reset(std::size_t slots);
  // The entry of `socket` on `context`; `slot` is its dense slot or kNoSlot.
  [[nodiscard]] MemoValue* find(std::uint32_t context, std::uint32_t slot, std::string_view socket);
  void set(std::uint32_t context, std::uint32_t slot, std::string_view socket, MemoValue value);
  [[nodiscard]] Sparse enter_iteration();
  void leave_iteration(Sparse&& outer) noexcept;

 private:
  std::vector<MemoValue> dense_;
  Sparse sparse_;
  std::size_t depth_{};
};

// A compiled writer's state in this pass. `compiled` and `lists` borrow the cache and its index.
struct PassWriter final {
  Context context;
  const GraphEvaluationCache::Writer* compiled{};
  const detail::GraphProgramIndex* index{};
  std::size_t position{};  // in GraphEvaluationCache::writers and GraphProgramIndex::writers
  Uuid target;
  MemoValue value;
};

struct GraphPass final {
  GraphPass(const Document& document, double frame, const Document* authored, GraphEvaluationCache& cache,
            std::span<const GraphNodeRef> inspected, const GeometryEvaluationContext& geometry_context,
            const std::function<bool(const Uuid&)>& include_owner, const ImagePixelResolver& images,
            const SoundAudioResolver& audio, std::int64_t preview_iteration, std::stop_token cancellation,
            const EvalContext* outer, GraphEvaluation& result);
  GraphPass(const GraphPass&) = delete;
  GraphPass& operator=(const GraphPass&) = delete;

  // The call's inputs; each outlives the pass.
  const Document& document;
  double frame;
  const Document* authored;
  GraphEvaluationCache& cache;
  detail::GraphProgramIndex& index;
  std::span<const GraphNodeRef> inspected;
  const GeometryEvaluationContext& geometry_context;
  const std::function<bool(const Uuid&)>& include_owner;
  const ImagePixelResolver& images;
  const SoundAudioResolver& audio;
  std::int64_t preview_iteration;
  std::stop_token cancellation;
  const EvalContext* outer;
  GraphEvaluation& result;
  // Pinned Data Source tables (data-sources.md 3.2); when null, pass_data_tables parses the
  // document's embedded data once per pass into `embedded_tables`.
  const DataTableSnapshot* data_tables{};
  std::shared_ptr<const DataTableSnapshot> embedded_tables;
  std::uint64_t pass{};  // GraphEvaluationCache::passes of this pass
  bool retained{};       // the cache outlives the call
  std::size_t used_expansions{};               // retained expansions this pass evaluated
  std::unordered_set<Uuid> checked_definitions;  // Node Group definitions this pass looked up

  // Compiled by compile_graph_pass.
  std::deque<GraphSlot> slots;
  std::vector<Context> contexts;
  std::deque<NodeGraphTag> resolved;  // instance and linked-settings graphs of this pass
  std::vector<PassWriter> writers;
  // Inspections, viewers and diagnostics of expanded nodes publish the authored node they stand
  // for; with inspection requests, each order item's own context and socket (inspect_value).
  std::vector<std::pair<std::uint32_t, std::string>> order_raw;
  // Track Sample placement chains by context, one per pass.
  std::unordered_map<std::uint32_t, std::vector<Uuid>> placement_chains;
  // Surface Stabilize results per context (one computation serves every output socket).
  std::unordered_map<std::uint32_t, PerspectiveStabilization> stabilizations;
  // Solved Camera Sample results per context (null: no published camera; the string: a structural problem).
  std::unordered_map<std::uint32_t, std::pair<std::optional<SolvedCameraOutput>, std::string>> solved_cameras;
  // Landmark Sample results per context (position and Valid; the string: a structural problem).
  std::unordered_map<std::uint32_t, std::pair<std::optional<std::pair<std::array<double, 3>, bool>>, std::string>> landmarks;

  GraphMemo memo;
  // Operation argument buffers by recursion depth (evaluate_operation).
  // A deque: a node that evaluates other nodes while it runs (Image Trace) keeps its own buffer.
  std::deque<std::vector<GraphValue>> arguments;
  std::size_t argument_depth{};
  std::unordered_map<std::uint32_t, GraphRaycastResult> ray_results;
  std::unordered_map<std::uint32_t, std::pair<std::optional<GraphRollResult>, std::string>> roll_results;
  // Read sockets' catalog entries, one lookup per target and socket per pass.
  struct ReadSpec final {
    std::string socket;
    const GraphWriteProperty* spec{};             // null: unavailable; else `owned` or a program entry's
    std::unique_ptr<const GraphWriteProperty> owned;
  };
  std::unordered_map<Uuid, std::vector<ReadSpec>> read_specs;
  std::optional<GraphRaycastContext> raycasts;
  std::optional<GraphFieldContext> fields;
  std::optional<GraphTrackSampler> tracks;  // one tracker resolution per pass for every Track Sample
  GraphResourceContext resources, authored_resources;
  std::size_t constructed_fields{};
  std::size_t constructed_effectors{};
  std::shared_ptr<Document> field_workspace;
  GraphWriteValidation validation;
  std::vector<GraphFailedWrite> failed_writes;  // coupled groups publish together (spec 6.6)
  // Owners of a graph that reads a Solved Camera Sample (pass_solved_camera_owner; built on first use).
  std::optional<std::vector<Uuid>> solved_camera_owners;
  // Track Sample placements: this pass's (top) transform writes, and the writes of a footage's
  // stabilizing Corner Pins (its plate warp, tracking_plate_warp.hpp), applied to a copy.
  std::optional<Document> placed;
  std::unordered_map<Uuid, std::vector<std::size_t>> transform_writers;
  std::unordered_set<std::size_t> placed_writers;
  bool indexed_transforms{};
  std::optional<Document> geometry_document;  // the pass's writes applied, for Bend owners
  GraphLoopRuntime loops;
};

// The pass's Data Source tables: the pinned snapshot, or the document's embedded data.
const DataTableSnapshot* pass_data_tables(GraphPass& pass);
void pass_diagnose(GraphPass&, const Context&, std::string text);
// A diagnostic without a node context (compile and expansion problems).
void pass_diagnose(GraphPass&, GraphDiagnostic diagnostic);
// Appends an inspection of `ctx` to the pass's order (bounded by GraphEvaluationCache::limit).
void pass_order(GraphPass&, const Context&, const std::optional<GraphValue>& value, std::string_view socket = {});
// The published inspection of `ctx`'s `socket`: the authored node an expanded node stands for.
[[nodiscard]] GraphEvaluation::Inspection pass_inspection(const Context&, std::optional<GraphValue> value, std::string socket);
// `slot` is the socket's dense slot when the caller knows it (a wire), else kNoSlot.
[[nodiscard]] std::optional<GraphValue> pass_evaluate(GraphPass&, const Context&, std::string_view socket,
                                                      std::uint32_t slot = kNoSlot);
[[nodiscard]] std::optional<GraphValue> pass_input(GraphPass&, const Context&, std::size_t port);
[[nodiscard]] std::optional<GraphValue> pass_write(GraphPass&, std::size_t writer);
// Writers of one component are valid when they belong to distinct graph tags on the same object;
// destination lists are in stack order.
[[nodiscard]] bool pass_stacked(const GraphPass&, const std::vector<std::size_t>& writers) noexcept;
// The writer below a reader's graph tag in the same object's stack, if any.
[[nodiscard]] std::optional<std::size_t> pass_previous_writer(const GraphPass&, const std::vector<std::size_t>& writers,
                                                              const Context& reader) noexcept;
// A read of a coupled group's writer (6.6) fails when any writer of that group fails this pass.
[[nodiscard]] bool pass_coupled_failed(GraphPass&, std::size_t writer);
// Whether `owner`'s camera channels are one coupled group (6.6): it owns a graph that reads a Solved
// Camera Sample (a Solved Camera). Other cameras' writes stay independent (review m2).
[[nodiscard]] bool pass_solved_camera_owner(GraphPass&, const Uuid& owner);
// The sampled document with this pass's writes of `chain`'s transforms, or null without any.
[[nodiscard]] const Document* pass_track_placement(GraphPass&, const std::vector<Uuid>& chain, std::string& error);

// Node families (node_graph_pass_queries.cpp): property reads and the query nodes.
[[nodiscard]] bool graph_reads_property(PropertyGraphNodeKind) noexcept;
[[nodiscard]] std::optional<GraphValue> evaluate_property_read(GraphPass&, const Context&, std::string_view socket);
[[nodiscard]] bool graph_is_pass_query(PropertyGraphNodeKind) noexcept;
[[nodiscard]] std::optional<GraphValue> evaluate_pass_query(GraphPass&, const Context&, std::string_view socket);
// Surface Stabilize (node_graph_surface_stabilize.cpp; tracking_perspective_stabilization.hpp).
[[nodiscard]] std::optional<GraphValue> evaluate_surface_stabilize(GraphPass&, const Context&, std::string_view socket);
// Solved Camera Sample (node_graph_solved_camera.cpp; solved_camera.hpp).
[[nodiscard]] std::optional<GraphValue> evaluate_solved_camera(GraphPass&, const Context&, std::string_view socket);
// Records a published number (or Lens Model text) write as a Solved Camera write (GraphEvaluation::solved_writes) when
// its input is the Solved Camera Sample socket that drives `property`.
void pass_solved_write(GraphPass&, const PassWriter&, const Uuid& owner, std::string_view property);
// Landmark Sample (node_graph_landmark.cpp; node_graph_landmark.hpp).
[[nodiscard]] std::optional<GraphValue> evaluate_landmark_sample(GraphPass&, const Context&, std::string_view socket);
}  // namespace vecto::core::graph_engine
