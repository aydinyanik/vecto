// GAME-051: the character's Actions as a Godot AnimationLibrary (animation_library.hpp), and
// VectoCharacterData::get_animation_library.

#include "animation_library.hpp"

#include "driven_layers.hpp"
#include "vecto_character_data.hpp"

#include "vecto_runtime/format.hpp"

#include <godot_cpp/classes/animation.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_godot {

namespace {

using godot::Animation;

godot::String string_of(std::string_view text) {
    return godot::String::utf8(text.data(), static_cast<int64_t>(text.size()));
}

std::string_view text_of(const vecto_runtime::Character& character, std::uint32_t index) {
    return index == vecto_runtime::kNone ? std::string_view() : character.string(index);
}

// GAME-050: `node` is the path from the mixer's Root Node to the character node.
int32_t add_value_track(Animation& animation, const godot::String& node, const std::string& key, const char* property) {
    const int32_t track = animation.add_track(Animation::TYPE_VALUE);
    animation.track_set_path(track, godot::NodePath(node + godot::String(":") + string_of("actions/" + key + "/" + property)));
    animation.value_track_set_update_mode(track, Animation::UPDATE_CONTINUOUS);
    animation.track_set_interpolation_type(track, Animation::INTERPOLATION_LINEAR);
    // No interpolation from the last key back to the first: time jumps to 0 at the loop.
    animation.track_set_interpolation_loop_wrap(track, false);
    return track;
}

godot::Ref<Animation> make_animation(const vecto_runtime::Character& character, std::uint32_t action,
                                     const std::vector<std::string>& keys, const godot::String& node) {
    const vecto_runtime::ActionRecord record = character.action(action);
    const double rate = record.frame_rate > 0.0f ? static_cast<double>(record.frame_rate) : 1.0;
    const double length = static_cast<double>(record.duration) / rate;

    godot::Ref<Animation> animation;
    animation.instantiate();
    animation->set_length(length);
    animation->set_step(1.0 / rate);
    animation->set_loop_mode(record.loop != 0 ? Animation::LOOP_LINEAR : Animation::LOOP_NONE);

    for (std::uint32_t other = 0; other < keys.size(); ++other) {
        const int32_t time = add_value_track(*animation.ptr(), node, keys[other], "time");
        const int32_t weight = add_value_track(*animation.ptr(), node, keys[other], "weight");
        if (other == action) {
            animation->track_insert_key(time, 0.0, 0.0);
            if (length > 0.0) {
                animation->track_insert_key(time, length, length);
            }
            animation->track_insert_key(weight, 0.0, 1.0);
        } else {
            animation->track_insert_key(time, 0.0, 0.0);
            animation->track_insert_key(weight, 0.0, 0.0);
        }
    }

    if (record.event_key_count > 0) {
        const int32_t calls = animation->add_track(Animation::TYPE_METHOD);
        animation->track_set_path(calls, godot::NodePath(node));
        for (std::uint32_t offset = 0; offset < record.event_key_count; ++offset) {
            const vecto_runtime::EventKeyRecord key = character.event_key(record.first_event_key + offset);
            if (key.event >= character.event_count()) {
                continue;
            }
            const vecto_runtime::EventRecord event = character.event(key.event);
            // The key's overrides, else the event's defaults (as the runtime fires them).
            const std::int32_t integer = (key.flags & vecto_runtime::kEventKeyInteger) != 0 ? key.integer
                                                                                            : event.integer;
            const float number = (key.flags & vecto_runtime::kEventKeyNumber) != 0 ? key.number : event.number;
            const std::uint32_t text = (key.flags & vecto_runtime::kEventKeyText) != 0 ? key.text : event.text;
            godot::Array args;
            args.push_back(string_of(keys[action]));
            args.push_back(string_of(text_of(character, event.name)));
            args.push_back(static_cast<int64_t>(integer));
            args.push_back(static_cast<double>(number));
            args.push_back(string_of(text_of(character, text)));
            godot::Dictionary call;
            call["method"] = godot::StringName("_animation_event");
            call["args"] = args;
            animation->track_insert_key(calls, static_cast<double>(key.frame) / rate, call);
        }
    }
    return animation;
}

}  // namespace

void clear_animation_library(godot::AnimationLibrary& library) {
    const godot::TypedArray<godot::StringName> existing = library.get_animation_list();
    for (int64_t index = 0; index < existing.size(); ++index) {
        library.remove_animation(existing[index]);
    }
}

void fill_animation_library(const vecto_runtime::Character& character, godot::AnimationLibrary& library,
                            const godot::String& node) {
    clear_animation_library(library);
    const std::vector<std::string> keys = action_keys(character);
    for (std::uint32_t action = 0; action < keys.size(); ++action) {
        library.add_animation(godot::StringName(string_of(keys[action])),
                              make_animation(character, action, keys, node));
    }
}

godot::Ref<godot::AnimationLibrary> VectoCharacterData::get_animation_library() {
    if (animations_.is_null()) {
        animations_.instantiate();
        animations_revision_ = revision_ - 1;
    }
    if (animations_revision_ != revision_) {
        animations_revision_ = revision_;
        if (valid_) {
            fill_animation_library(character_, *animations_.ptr());
        } else {
            const godot::TypedArray<godot::StringName> existing = animations_->get_animation_list();
            for (int64_t index = 0; index < existing.size(); ++index) {
                animations_->remove_animation(existing[index]);
            }
        }
    }
    return animations_;
}

}  // namespace vecto_godot
