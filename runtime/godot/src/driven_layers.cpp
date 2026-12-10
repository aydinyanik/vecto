// GAME-051: driven properties and layers (driven_layers.hpp).

#include "driven_layers.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace vecto_godot {

namespace {

constexpr std::string_view kPrefix = "actions/";
constexpr std::string_view kTime = "/time";
constexpr std::string_view kWeight = "/weight";

bool ends_with(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

double positive_or_zero(double value) {
    return std::isfinite(value) && value > 0.0 ? value : 0.0;
}

}  // namespace

std::vector<std::string> action_keys(const vecto_runtime::Character& character) {
    const std::uint32_t count = character.action_count();
    std::vector<std::string> keys;
    keys.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        std::string key(character.string(character.action(index).name));
        for (char& c : key) {
            if (c == '/' || c == ':' || c == ',' || c == '[') {
                c = '_';
            }
        }
        if (key.empty()) {
            key = "action_" + std::to_string(index);
        } else if (std::find(keys.begin(), keys.end(), key) != keys.end()) {
            key += "_" + std::to_string(index);
        }
        keys.push_back(std::move(key));
    }
    return keys;
}

DrivenProperty parse_driven_property(std::string_view name, std::span<const std::string> keys) {
    DrivenProperty result;
    if (name.size() <= kPrefix.size() || name.substr(0, kPrefix.size()) != kPrefix) {
        return result;
    }
    std::string_view rest = name.substr(kPrefix.size());
    bool weight = false;
    if (ends_with(rest, kWeight)) {
        weight = true;
        rest.remove_suffix(kWeight.size());
    } else if (ends_with(rest, kTime)) {
        rest.remove_suffix(kTime.size());
    } else {
        return result;
    }
    for (std::size_t index = 0; index < keys.size(); ++index) {
        if (keys[index] == rest) {
            result.action = static_cast<std::uint32_t>(index);
            result.weight = weight;
            return result;
        }
    }
    return result;
}

void DrivenState::prepare(const vecto_runtime::Character& character, std::uint64_t character_revision) {
    if (revision == character_revision && keys.size() == character.action_count()) {
        return;
    }
    revision = character_revision;
    keys = action_keys(character);
    time.assign(keys.size(), 0.0);
    weight.assign(keys.size(), 0.0);
    layers.clear();
    layers.reserve(keys.size());
    dirty = true;
}

void DrivenState::reset() {
    active = false;
    dirty = false;
    revision = 0;
    keys.clear();
    time.clear();
    weight.clear();
    layers.clear();
}

double driven_share(const DrivenState& state, std::uint32_t action) {
    if (action >= state.weight.size()) {
        return 0.0;
    }
    double total = 0.0;
    for (const double value : state.weight) {
        total += positive_or_zero(value);
    }
    const double share = positive_or_zero(state.weight[action]);
    return total > 1.0 ? share / total : share;
}

void build_driven_layers(DrivenState& state) {
    state.layers.clear();
    double total = 0.0;
    for (const double value : state.weight) {
        total += positive_or_zero(value);
    }
    const double scale = total > 1.0 ? 1.0 / total : 1.0;
    // Layers in Action order, bottom to top. A layer's weight w makes it contribute
    // w * (product of (1 - w) of the layers above it); choosing w = share / (what the
    // layers above leave over) makes each Action contribute exactly its share.
    for (std::size_t index = 0; index < state.weight.size(); ++index) {
        const double share = positive_or_zero(state.weight[index]) * scale;
        if (!(share > 0.0)) {
            continue;
        }
        vecto_runtime::DrivenLayer layer;
        layer.action = static_cast<std::uint32_t>(index);
        layer.time = state.time[index] / state.weight[index];
        layer.weight = share;  // the share for now; turned into the layer weight below
        state.layers.push_back(layer);
    }
    double above = 0.0;  // sum of the shares of the layers above
    for (std::size_t index = state.layers.size(); index-- > 0;) {
        vecto_runtime::DrivenLayer& layer = state.layers[index];
        const double share = layer.weight;
        const double left = 1.0 - above;
        layer.weight = left > share ? share / left : 1.0;
        above += share;
    }
}

}  // namespace vecto_godot
