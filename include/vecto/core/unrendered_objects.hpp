#pragma once

#include <cstdint>
#include <string_view>

namespace vecto::core {

class Document;
struct Uuid;

// Objects whose shape and place in the hierarchy keep them out of every rendered frame and
// simulation, unless another object reads them:
// - canvas: a childless plain Null or Bone whose ancestors are untagged, non-clipping plain
//   Nulls and Bones. Only its canvas handle (an empty-parent manipulation proxy) and the Bone
//   overlay show it. For edits of its own values, also such a Null or Bone that holds nothing
//   any frame shows: Nulls and Bones (a Bone chain), and shapes, paths, text, Instances and
//   still images that an object below it switches off (the nearest set visibility on the way
//   up to it is Off, so its own visibility shows nothing). None of them carries a tag, a node
//   graph or a visibility key; the document has no animation clips; and no Deformer or
//   Generator sits beside the holder or its ancestors (Path Outline and Edge Highlight consume
//   hidden input).
// - helper: a childless Effector or Field below such Nulls. Only objects that list it act on it.
// - particle_system: a childless plain Null or 3D particle Condition inside a 3D particle
//   system, below Conditions, Particle Groups and plain Nulls only. A Condition gates only the
//   operators nested in it, and the system's walk draws no handles there.
enum class UnrenderedObject : std::uint8_t { none, canvas, helper, particle_system };

// What an edit to such an object changes:
// - placement: its presence or its place among its siblings (creating, deleting, reordering).
//   An FX Layer that reaches a number of preceding siblings counts it among them, so beside
//   one the object is not unrendered.
// - values: its own values only (transform, name, display, keys). The siblings an FX Layer
//   reaches stay the same ones.
enum class UnrenderedEdit : std::uint8_t { placement, values };

[[nodiscard]] UnrenderedObject unrendered_placement(const Document&, const Uuid&,
    UnrenderedEdit edit = UnrenderedEdit::placement) noexcept;

// unrendered_placement, when moreover nothing can read the object: no other record of the
// document references it, (for canvas objects and helpers) its ancestors or what it holds, none
// of them publishes selection sets, is a Selection Object member or carries a name a node graph
// selects children by. An appearance record counts as a reader of its owner, except for held
// objects, whose own paint draws nothing while they are hidden. References come from a scan of the document's encoding, kept until another
// object changes.
[[nodiscard]] UnrenderedObject unrendered_object(const Document&, const Uuid&,
    UnrenderedEdit edit = UnrenderedEdit::placement) noexcept;

// Whether an owner-relative node graph reference (attached, linked or in a group definition)
// selects a child by `name`: an object of that name can change what the graph resolves, by
// being found or by making the name ambiguous.
[[nodiscard]] bool graph_child_name(const Document&, std::string_view name) noexcept;
// Whether a node graph can read the object: one names it, absolutely or by graph_child_name.
[[nodiscard]] bool graph_reads_object(const Document&, const Uuid&) noexcept;

}  // namespace vecto::core
