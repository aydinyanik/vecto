// GAME-051: the character's Actions as a Godot AnimationLibrary.
//
// One Animation per Action, named by its key (driven_layers.hpp: action_keys), with the
// Action's length (duration / frame rate), step (1 / frame rate) and Loop (linear loop or
// none). Its tracks address the VectoCharacter node as the AnimationMixer's root node
// (an AnimationPlayer or AnimationTree that is a child of the character node, with the
// default root node ".."):
//
//   * ".:actions/<key>/time" and ".:actions/<key>/weight" for every Action: the Animation's
//     own Action gets time 0 -> length (linear) and weight 1; every other Action time 0 and
//     weight 0, so playing one Animation also clears what another one left behind;
//   * a method track on "." with one `_animation_event(key, name, integer, number, text)`
//     call per event key of the Action, at the key's time (the node emits `event` from it,
//     see vecto_character.hpp).
#pragma once

#include "vecto_runtime/character.hpp"

#include <godot_cpp/classes/animation_library.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/string.hpp>  // GAME-050

namespace vecto_godot {

// Replaces every Animation in `library` by those of `character`. GAME-050: `node` is the
// path from the mixer's Root Node to the character node ("." for a child player).
void fill_animation_library(const vecto_runtime::Character& character, godot::AnimationLibrary& library,
                            const godot::String& node = ".");
// GAME-050: removes every Animation from `library`.
void clear_animation_library(godot::AnimationLibrary& library);

}  // namespace vecto_godot
