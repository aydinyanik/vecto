// GAME-035: Draw Order in the Godot binding (draw_order_render.hpp).

#include "draw_order_render.hpp"

#include "mesh_render.hpp"

#include <godot_cpp/classes/rendering_server.hpp>

#include <algorithm>
#include <numeric>

namespace vecto_godot {

using godot::RenderingServer;

void split_runs_per_slot(MeshLayout& layout, const vecto_runtime::Character& character) {
    std::vector<MeshRun> runs;
    for (std::uint32_t quad = 0; quad < static_cast<std::uint32_t>(layout.quads.size()); ++quad) {
        const QuadEntry& entry = layout.quads[quad];
        const auto blend = static_cast<vecto_runtime::BlendMode>(character.slot(entry.slot).blend);
        if (!runs.empty()) {
            MeshRun& last = runs.back();
            const QuadEntry& previous = layout.quads[quad - 1];
            if (previous.slot == entry.slot && last.page == entry.page && last.blend == blend) {
                ++last.quad_count;
                continue;
            }
        }
        runs.push_back(MeshRun{entry.page, blend, quad, 1});
    }
    layout.runs = std::move(runs);
}

void MeshAttachmentRender::slot_items(std::vector<std::pair<std::uint32_t, godot::RID>>& out) const {
    for (const Entry& entry : entries_) {
        out.emplace_back(entry.slot, entry.item);
    }
}

void DrawOrderRender::build(std::vector<std::pair<std::uint32_t, godot::RID>> items, std::uint32_t slot_count) {
    items_ = std::move(items);
    applied_.resize(slot_count);
    std::iota(applied_.begin(), applied_.end(), 0u);  // the order the items were built in
    place_.assign(slot_count, 0);
    sorted_.resize(items_.size());
}

void DrawOrderRender::clear() {
    items_.clear();
    applied_.clear();
}

bool DrawOrderRender::apply(std::span<const std::uint32_t> order) {
    if (items_.empty() || order.size() != applied_.size() || std::equal(order.begin(), order.end(), applied_.begin())) {
        return false;
    }
    RenderingServer* server = RenderingServer::get_singleton();
    if (server == nullptr) {
        return false;
    }
    for (std::uint32_t place = 0; place < static_cast<std::uint32_t>(order.size()); ++place) {
        place_[order[place]] = place;
    }
    for (std::uint32_t item = 0; item < static_cast<std::uint32_t>(items_.size()); ++item) {
        sorted_[item] = {place_[items_[item].first], item};
    }
    std::sort(sorted_.begin(), sorted_.end());
    for (std::size_t index = 0; index < sorted_.size(); ++index) {
        server->canvas_item_set_draw_index(items_[sorted_[index].second].second, static_cast<int>(index));
    }
    std::copy(order.begin(), order.end(), applied_.begin());
    ++applied_count_;
    return true;
}

}  // namespace vecto_godot
