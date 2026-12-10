// GAME-051: the driven properties of VectoCharacter, without Godot types.
//
// Every Action of the character gets two node properties, `actions/<key>/time` and
// `actions/<key>/weight`. The generated Animation of an Action (animation_library.hpp)
// keys, on every Action, its time (0 to the length, linear) and weight (1) for its own
// Action and time 0, weight 0 for every other Action. Godot's AnimationMixer blends such a
// property as  default + sum(blend_i * (value_i - default))  with a default of 0 (verified
// in Godot 4.7, see the GAME-051 report), so for an Action played with blend share s at
// play time t the node receives
//
//   time = s * t,   weight = s.
//
// The Action's play time is time / weight, and its share of the pose is weight. Because
// every generated Animation keys every Action, Godot's non-deterministic (normalising)
// mode gives the same ratios.
//
// The shares become the layers of the core's driven mode (vecto_runtime::Mixer::set_driven),
// which applies each layer over the ones below it by (1 - w) * below + w * layer. The layer
// weights are chosen so that each Action contributes exactly its share and the setup pose
// the rest (1 - sum of shares). Shares above 1 in total are scaled down to 1.
#pragma once

#include "vecto_runtime/character.hpp"
#include "vecto_runtime/mixer.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_godot {

// The property key of each Action: its name with the characters Godot does not allow in an
// animation name or in one property-path step ('/', ':', ',', '[') replaced by '_', made
// unique by appending "_<index>" when two Actions would share a key ("action_<index>" for
// an empty name). The generated Animations are named by the same keys.
std::vector<std::string> action_keys(const vecto_runtime::Character& character);

// Which driven property a property name addresses.
struct DrivenProperty {
    std::uint32_t action = vecto_runtime::kNone;
    bool weight = false;  // false: time
};

// Parses "actions/<key>/time" or "actions/<key>/weight" against `keys`.
DrivenProperty parse_driven_property(std::string_view name, std::span<const std::string> keys);

// The values the animation system wrote, per Action, and the layers made from them.
struct DrivenState {
    bool active = false;         // the animation system drives the node
    bool dirty = false;          // values changed since the layers were last applied
    bool flush_pending = false;  // a deferred redraw is queued
    std::uint64_t revision = 0;  // character revision the keys belong to
    std::vector<std::string> keys;
    std::vector<double> time;    // blended `time` property per Action (share * play time)
    std::vector<double> weight;  // blended `weight` property per Action (share)
    std::vector<vecto_runtime::DrivenLayer> layers;

    // Sizes the per-Action values for `character` (keeps values when the revision is the same).
    void prepare(const vecto_runtime::Character& character, std::uint64_t character_revision);
    void reset();
};

// The share of `action` in the pose: its weight, 0 when not positive or not finite, scaled
// down when the shares add up to more than 1.
double driven_share(const DrivenState& state, std::uint32_t action);

// Rebuilds state.layers from state.time and state.weight (see the header comment).
void build_driven_layers(DrivenState& state);

}  // namespace vecto_godot
