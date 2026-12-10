#pragma once

// Conformance (docs/plans/game-character-runtime.md section 9): a reference pose written
// by an exporter from its own evaluation, and the comparison of the runtime's pose of
// the exported file with it. `vchar conform` and Vecto's export use the same code.
//
// Reference file (JSON, version 1). Members in this order; unknown members are errors:
//   "reference": "vecto-character-conformance"
//   "version":   1
//   "character": the character's name (information only)
//   "nodes":     node ids, the order of every pose's "world" rows
//   "slots":     slot ids, the order of every pose's "corners" rows
//   "poses":     [{"action": name or null (the setup pose), "frame": action-local frame,
//                  "world": [[a, b, c, d, tx, ty], ...]  one row per node, the node's
//                                                         world (joint) frame,
//                  "corners": [[x0, y0, x1, y1, x2, y2, x3, y3], ...] or null per slot:
//                                                         the region quad's top-left,
//                                                         bottom-left, bottom-right and
//                                                         top-right corners, null when
//                                                         the slot draws nothing}]
// Character space, document units, as in runtime/spec/format.md section 9.
//
// GAME-030, optional pose member `"mix"` (after `"frame"`): {"action": name, "frame": f,
// "duration": seconds, "elapsed": seconds}. The pose's action played to its `"frame"` while
// `mix.action` was started with a crossfade of `duration` seconds that has run for `elapsed`
// seconds and stands at its own frame `f` (runtime/spec/format.md section 12).
// GAME-010, optional (written only when the character has mesh attachments):
//   "mesh_slots": slot ids showing a mesh attachment, after "slots"; the order of every
//                 pose's "vertices" rows. Their "corners" rows are null.
//   pose "vertices": [[x0, y0, x1, y1, ...] or null, ...], after "corners": one row per
//                 mesh slot, the render vertices of its mesh in mesh order; null when the
//                 slot draws nothing.
//   "mesh_outlines": after "mesh_slots": per mesh slot, the drawn artwork's outline at rest
//                 as contours [[x0, y0, x1, y1, ...], ...] in the mesh's binding space.
//   pose "outlines": after "vertices": per mesh slot, the contours Vecto draws in that pose
//                 (its evaluated path, flattened), character space; null when nothing is drawn.
//                 The comparison reports the largest distance between them and the rest
//                 outline carried by the runtime's mesh (a measure, not a pass/fail value).
// GAME-011, optional pose member `"solve"` (after "outlines"; written only when the character
// has Live Mesh bindings): [{"maps": [[a, b, c, d, tx, ty], ...], "vertices": [[x0, y0, ...],
// ...]}, ...], one entry per SOLV binding: the exporter's own rest-to-posed map of each bone
// of the binding in the binding space (its Influence applied) and, per solve mesh of the
// binding, the solve-mesh vertices the exporter solved from them (binding space). The runtime
// solves the same maps with runtime/solver and compares every vertex bit for bit on the same
// machine (decision D8), within the position tolerance across platforms.
// GAME-012, optional pose member `"order"` (after "solve"; written only when the character has
// Live Mesh attachments): {"in_front": [f, ...], "triangles": [[t0, t1, ...] or null, ...]}:
// the In Front the exporter's own evaluation gave each SOLV bone (table 1 order) in that pose,
// and one row per mesh slot: the mesh's triangle indices (MESH table 2, relative to the mesh)
// in the order the exporter stacks them by those values; null for a mesh without one
// (Weighted). The runtime stacks the same values with runtime/solver and must give the same
// order, exactly, on every tolerance (as the solve check poses the exporter's bone maps). What
// the runtime's pose drew from its own In Front (32-bit track keys) is counted as a measure.
// GAME-033, optional (written only when the character has sequence attachments):
//   "sequence_slots": slot ids showing a sequence attachment, after "mesh_outlines" (or
//                 where it would be); the order of every pose's "cels" rows. Their
//                 "corners" rows hold the shown frame's quad.
//   pose "cels": [frame or null, ...], last member: one entry per sequence slot, the frame
//                 of its sequence that the slot shows (a Drawing Layer's cel), null when it
//                 shows nothing. Compared exactly.
// GAME-032, optional pose member `"skin"` (after "frame", or after "mix"): a skin name, or null
// for no skin; the runtime shows exactly that skin (Instance::set_skin) before posing. Without
// it the pose shows the setup skin. Its "cels" give each skin's picture.
// GAME-035, optional pose member `"slot_order"` (last; written only when the character has Draw
// Order): [i, ...], every slot once, as indices into "slots", back to front: the order Vecto drew
// the parts in. The runtime's slot order after Draw Order (Instance::slot_order) must be the
// same, exactly.
// GAME-013: no new members. The "vertices" rows of a mesh the runtime corrects (CORR) are
// compared against the drift the file states instead of the position tolerance.

#include "vecto_runtime/character.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime::tools {

// GAME-030: the crossfade of a reference pose.
struct ReferenceMix {
  std::string action;
  double frame = 0;
  double duration = 0;
  double elapsed = 0;
};

// GAME-011: one Live Mesh binding in a reference pose.
struct ReferenceSolve {
  std::vector<std::array<double, 6>> maps;      // per bone of the binding
  std::vector<std::vector<double>> vertices;    // per solve mesh: x0, y0, x1, y1, ...
};

struct ReferencePose {
  std::string action;  // empty: the setup pose
  double frame = 0;
  std::vector<std::array<double, 6>> world;
  std::vector<std::optional<std::array<double, 8>>> corners;
  // GAME-030: set for a crossfade pose.
  std::optional<ReferenceMix> mix;
  // GAME-032: the skin game code shows (empty: none); nullopt: the setup skin.
  std::optional<std::string> skin;
  std::vector<std::optional<std::vector<double>>> vertices;  // GAME-010: one row per mesh slot
  std::vector<std::optional<std::vector<std::vector<double>>>> outlines;  // GAME-010: per mesh slot
  std::vector<ReferenceSolve> solve;  // GAME-011: per SOLV binding; empty without Live Mesh
  std::vector<std::optional<std::vector<std::uint32_t>>> order;  // GAME-012: per mesh slot; empty: none
  std::vector<double> order_in_front;  // GAME-012: per SOLV bone, the In Front the order is stacked by
  std::vector<std::optional<std::uint32_t>> cels;  // GAME-033: one entry per sequence slot
  // GAME-035: the slots back to front (indices into Reference::slots); empty: not compared.
  std::vector<std::uint32_t> slot_order;
};

struct Reference {
  std::string character;
  std::vector<std::string> nodes;
  std::vector<std::string> slots;
  std::vector<std::string> mesh_slots;  // GAME-010: order of every pose's "vertices" rows
  std::vector<std::vector<std::vector<double>>> mesh_outlines;  // GAME-010: per mesh slot, rest contours
  std::vector<std::string> sequence_slots;  // GAME-033: order of every pose's "cels" entries
  std::vector<ReferencePose> poses;
};

bool read_reference(std::string_view text, Reference& out, std::string& error);
// Fixed member order, one pose per line group, shortest round-trip numbers.
std::string write_reference(const Reference& reference);

// Section 9 tolerances. Positions (translations and corners) may differ by
// `tolerance * max(1, extent)` units, where extent is the largest absolute coordinate in
// the reference: the format stores 32-bit floats, so an absolute bound would be finer
// than the stored values for a large character. The unit-free matrix entries a, b, c, d
// may differ by `tolerance * max(1, |value|)`.
enum class Tolerance { same_machine, across_platforms };
double tolerance_value(Tolerance tolerance) noexcept;

struct ConformResult {
  bool passed = false;
  // Set when the reference does not fit the character (an unknown node, slot or
  // action, or a row of the wrong size). Nothing was compared then.
  std::string error;
  std::size_t poses = 0;
  std::size_t values = 0;
  // Largest position difference in units, and where it is.
  double largest = 0;
  double position_limit = 0;
  std::string action;  // empty: the setup pose
  double frame = 0;
  std::string element;   // node or slot name
  std::string quantity;  // "tx", "ty", "corner 3 x", ...
  // Largest difference of the matrix entries a, b, c, d.
  double largest_linear = 0;
  // GAME-022: positions a Path Follow entry places (its owner, the nodes below it and their
  // cutouts) are compared within position_limit + path_limit (kPathFlatteningTolerance, the path
  // attachment's stated flattening tolerance); how many, and the largest difference.
  double path_limit = 0;
  std::size_t path_values = 0;
  double largest_path = 0;
  // Values beyond their tolerance, and the first of them in words.
  std::size_t failures = 0;
  std::string first_failure;
  // GAME-010: largest distance between Vecto's drawn outline and the outline the runtime's
  // mesh draws (reference "outlines"), and where. A measure, not part of `passed`.
  double largest_outline = 0;
  std::string outline_action;  // empty: the setup pose
  double outline_frame = 0;
  std::string outline_element;  // slot name
  // GAME-011: solve-mesh coordinates compared (reference "solve") and how many differ from
  // the reference's bits; on the same machine each difference is a failure.
  std::size_t solve_values = 0;
  std::size_t solve_differences = 0;
  double largest_solve = 0;  // largest solve-mesh coordinate difference, in units
  // GAME-013: render vertices of corrected meshes, compared as distances against the drift
  // their file states (drift_max) plus the position limit: how many, the largest distance and
  // the largest limit. A mesh of a file exported with both data sets is compared exactly as
  // Live Mesh and, posed again with corrections, against its drift.
  std::size_t drift_values = 0;
  double largest_drift = 0;
  double drift_limit = 0;
  // GAME-012: triangle places compared (reference "order") and how many draw another triangle.
  std::size_t order_values = 0;
  std::size_t order_differences = 0;
  // GAME-012: triangle places where the pose, from its own In Front values, drew another
  // triangle than the reference (a measure, not part of `passed`).
  std::size_t order_drift = 0;
};

// Poses the character at every reference pose and compares node world frames and slot
// quads. The reference names nodes and slots by id.
ConformResult conform(const Reference& reference, const Character& character, Tolerance tolerance);

}  // namespace vecto_runtime::tools
