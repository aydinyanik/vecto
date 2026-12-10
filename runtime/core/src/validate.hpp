#pragma once

#include "vecto_runtime/character.hpp"

namespace vecto_runtime {

// Checks every record rule of the specification on a character whose container and
// string table are already valid. On failure fills `status` and returns false.
bool validate_character(const Character& character, LoadStatus& status);

// GAME-010: the rules of mesh attachments (MESH) and their weights (WGHT), and their
// feature bits. Defined in mesh_validate.cpp.
bool validate_meshes(const Character& character, LoadStatus& status);

// GAME-011: the rules of Live Mesh solve meshes (SOLV) and their feature bit. Defined in
// solve_validate.cpp; runs after validate_meshes.
bool validate_solve(const Character& character, LoadStatus& status);
// GAME-033: the rules of sequence attachments (SEQN), sequence_frame keys and their
// feature bit. Defined in sequence_attachment.cpp.
bool validate_sequences(const Character& character, LoadStatus& status);
// GAME-013: the rules of pose-driven corrections (CORR), the export_mode values 2 and 3 and
// their feature bit. Defined in corrections.cpp; runs last.
bool validate_corrections(const Character& character, LoadStatus& status);
// GAME-014: the rules of Curve Follow bindings (CFOL) and their feature bit. Defined in
// curve_follow.cpp; runs after the corrections.
bool validate_curve_follow(const Character& character, LoadStatus& status);

// GAME-032: the rules of skins (SKNS), Active Skin keys and their feature bit. Defined in
// skins.cpp; runs before the Draw Order rules.
bool validate_skins(const Character& character, LoadStatus& status);

// GAME-035: the rules of Draw Order entries (DORD), draw_order keys and their feature bit.
// Defined in draw_order.cpp.
bool validate_draw_order(const Character& character, LoadStatus& status);

}  // namespace vecto_runtime
