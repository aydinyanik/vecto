#pragma once

// GAME-010: the optional mesh members of a conformance reference ("mesh_slots",
// "mesh_outlines" and each pose's "vertices" and "outlines"; see
// vecto_runtime_tools/conformance.hpp).

#include "json_value.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <span>
#include <string>
#include <vector>

namespace vecto_runtime::tools::mesh_reference {

// A missing member (null pointer) reads as empty.
bool read_mesh_slots(const json::Value* value, std::vector<std::string>& out, std::string& error);
bool read_vertices(const json::Value* value, ReferencePose& pose, std::string& error);

// The "mesh_slots" line, or nothing when the reference has no mesh slot.
std::string mesh_slots_text(const Reference& reference);
// The pose's "vertices" member with its leading separator, or nothing when the reference
// has no mesh slot.
std::string vertices_text(const Reference& reference, const ReferencePose& pose);

// Largest absolute coordinate of the pose's vertex rows.
double vertices_extent(const ReferencePose& pose);

// The outline members: "mesh_outlines" (top level) and each pose's "outlines". Written
// only when the reference has mesh outlines.
using Contours = std::vector<std::vector<double>>;
bool read_mesh_outlines(const json::Value* value, std::vector<Contours>& out, std::string& error);
bool read_outlines(const json::Value* value, ReferencePose& pose, std::string& error);
std::string mesh_outlines_text(const Reference& reference);
std::string outlines_text(const Reference& reference, const ReferencePose& pose);

// Largest distance, both ways, between the closed contours Vecto draws (`drawn`, character
// space) and the rest contours (`rest`, the mesh's binding space) carried by the posed
// mesh: each rest point moves with the barycentric weights of the rest triangle holding
// it. `posed` are the mesh's output vertices in mesh order.
double outline_difference(const Character& character, const MeshRecord& mesh, std::span<const Vertex> posed,
                          const Contours& rest, const Contours& drawn);

}  // namespace vecto_runtime::tools::mesh_reference
