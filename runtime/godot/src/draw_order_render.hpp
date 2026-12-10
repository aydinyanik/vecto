// GAME-035: Draw Order in the Godot binding (runtime/spec/format.md section 24). A character
// with Draw Order draws each slot as its own canvas item (its quads in one run, its mesh in its
// mesh item); a pose that changes the slot order only sets the items' draw indices again. A pose
// with the same order changes nothing.
#pragma once

#include "character_mesh.hpp"

#include <godot_cpp/variant/rid.hpp>

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace vecto_godot {

// Splits the runs of `layout` so that each run holds the quads of one slot.
void split_runs_per_slot(MeshLayout& layout, const vecto_runtime::Character& character);

class DrawOrderRender {
public:
    // The canvas items of the slots (a slot may have several), in any order.
    void build(std::vector<std::pair<std::uint32_t, godot::RID>> items, std::uint32_t slot_count);
    void clear();
    // Sets every item's draw index by its slot's place in `order` (back to front) when the
    // order differs from the one applied last; true when it did.
    bool apply(std::span<const std::uint32_t> order);
    // How many times apply() set the draw indices (for tests).
    std::uint64_t applied_count() const {
        return applied_count_;
    }
    // The slot order the items' draw indices hold now (empty before build()).
    std::span<const std::uint32_t> applied() const {
        return applied_;
    }

private:
    std::vector<std::pair<std::uint32_t, godot::RID>> items_;
    std::vector<std::uint32_t> applied_;
    std::vector<std::uint32_t> place_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sorted_;
    std::uint64_t applied_count_ = 0;
};

}  // namespace vecto_godot
