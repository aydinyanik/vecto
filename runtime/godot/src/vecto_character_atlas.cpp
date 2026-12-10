// GAME-044: atlas Sizes (runtime/spec/format.md section 21). The import plugin imports the
// pages of every Size as texture dependencies; the node draws one Size. Every Size has the same
// layout, so the pose's texture coordinates and page indices hold for each: only the bound
// textures change.
//
// Rule: `atlas_size` (default 1) is the wanted texels per texel of the main pages, which are
// the 1x pages whenever 1x was written. The node draws the Size nearest to it by factors of two
// (a tie takes the larger); a Size with a page that did not load is passed over, nearest first,
// and when none loaded fully the main Size is drawn as far as it loaded.

#include "vecto_character.hpp"
#include "vecto_character_data.hpp"

#include "vecto_runtime/atlas_variants.hpp"

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace vecto_godot {

void VectoCharacter::bind_atlas_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;
    ClassDB::bind_method(D_METHOD("set_atlas_size", "ratio"), &VectoCharacter::set_atlas_size);
    ClassDB::bind_method(D_METHOD("get_atlas_size"), &VectoCharacter::get_atlas_size);
    ClassDB::bind_method(D_METHOD("get_drawn_atlas_size"), &VectoCharacter::get_drawn_atlas_size);
    ClassDB::bind_method(D_METHOD("get_atlas_sizes"), &VectoCharacter::get_atlas_sizes);
    ADD_PROPERTY(PropertyInfo(godot::Variant::FLOAT, "atlas_size", godot::PROPERTY_HINT_RANGE, "0.25,4,0.25"),
                 "set_atlas_size", "get_atlas_size");
}

void VectoCharacter::set_atlas_size(double ratio) {
    const double wanted = std::isfinite(ratio) && ratio > 0 ? ratio : 1.0;
    if (wanted == atlas_size_) {
        return;
    }
    atlas_size_ = wanted;
    // The textures are bound when the render is built.
    render_built_ = false;
    upload();
}

double VectoCharacter::get_atlas_size() const {
    return atlas_size_;
}

int VectoCharacter::get_drawn_atlas_size() const {
    return drawn_atlas_size_;
}

godot::PackedFloat64Array VectoCharacter::get_atlas_sizes() const {
    godot::PackedFloat64Array ratios;
    if (instance_) {
        const vecto_runtime::Character& character = instance_->character();
        for (std::uint32_t size = 0; size < vecto_runtime::atlas_size_count(character); ++size) {
            ratios.push_back(vecto_runtime::atlas_size_ratio(character, size));
        }
    }
    return ratios;
}

godot::TypedArray<godot::Texture2D> VectoCharacter::atlas_pages(const godot::TypedArray<godot::Texture2D>& all) {
    drawn_atlas_size_ = 0;
    if (!instance_) {
        return all;
    }
    const vecto_runtime::Character& character = instance_->character();
    const std::uint32_t sizes = vecto_runtime::atlas_size_count(character);
    const std::uint32_t per_size = vecto_runtime::atlas_size_page_count(character);
    const auto loaded = [&](std::uint32_t size) {
        for (std::uint32_t page = 0; page < per_size; ++page) {
            const std::uint32_t index = vecto_runtime::atlas_size_page(character, size, page);
            if (index >= static_cast<std::uint32_t>(all.size())) {
                return false;
            }
            const godot::Ref<godot::Texture2D> texture = all[static_cast<std::int64_t>(index)];
            if (texture.is_null()) {
                return false;
            }
        }
        return true;
    };
    // Sizes nearest to the wanted ratio first (the order pick_atlas_size decides by).
    std::vector<std::uint32_t> order;
    for (std::uint32_t size = 0; size < sizes; ++size) {
        order.push_back(size);
    }
    const double wanted = std::log2(atlas_size_);
    std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
        const double ratio_a = vecto_runtime::atlas_size_ratio(character, a);
        const double ratio_b = vecto_runtime::atlas_size_ratio(character, b);
        const double distance_a = std::fabs(std::log2(ratio_a) - wanted);
        const double distance_b = std::fabs(std::log2(ratio_b) - wanted);
        if (distance_a != distance_b) {
            return distance_a < distance_b;
        }
        return ratio_a > ratio_b;
    });
    std::uint32_t chosen = 0;
    for (const std::uint32_t size : order) {
        if (loaded(size)) {
            chosen = size;
            break;
        }
    }
    drawn_atlas_size_ = static_cast<int>(chosen);
    godot::TypedArray<godot::Texture2D> pages;
    for (std::uint32_t page = 0; page < per_size; ++page) {
        const std::uint32_t index = vecto_runtime::atlas_size_page(character, chosen, page);
        pages.push_back(index < static_cast<std::uint32_t>(all.size()) ? all[static_cast<std::int64_t>(index)]
                                                                        : godot::Variant());
    }
    return pages;
}

}  // namespace vecto_godot
