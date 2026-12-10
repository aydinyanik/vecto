// GAME-031: VectoCharacter's events (vecto_character.hpp, the events block; the rules are
// runtime/spec/format.md section 13). The runtime fires event keys into the instance's event
// buffer while playback advances; the node drains it after each advance and emits
// event(name, integer, number, text) for each, in firing order.

#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vecto_godot {

namespace {

godot::String string_of(std::string_view text) {
    return godot::String::utf8(text.data(), static_cast<int64_t>(text.size()));
}

}  // namespace

void VectoCharacter::bind_event_methods() {
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;

    ClassDB::bind_method(D_METHOD("set_event_threshold", "threshold"), &VectoCharacter::set_event_threshold);
    ClassDB::bind_method(D_METHOD("get_event_threshold"), &VectoCharacter::get_event_threshold);
    ADD_SIGNAL(godot::MethodInfo("event", PropertyInfo(godot::Variant::STRING, "name"),
                                 PropertyInfo(godot::Variant::INT, "integer"),
                                 PropertyInfo(godot::Variant::FLOAT, "number"),
                                 PropertyInfo(godot::Variant::STRING, "text")));
}

void VectoCharacter::set_event_threshold(double threshold) {
    event_threshold_ = std::isfinite(threshold) ? std::clamp(threshold, 0.0, 1.0) : 0.5;
    if (instance_ != nullptr) {
        instance_->mixer().set_event_threshold(event_threshold_);
    }
}

double VectoCharacter::get_event_threshold() const {
    return event_threshold_;
}

void VectoCharacter::fire_single_events(double from_seconds, double to_seconds) {
    if (instance_ == nullptr) {
        return;
    }
    const vecto_runtime::Character& character = instance_->character();
    const std::uint32_t action = instance_->action_index();
    if (action == vecto_runtime::kNone) {
        return;
    }
    const vecto_runtime::ActionRecord record = character.action(action);
    const double rate = static_cast<double>(record.frame_rate);
    vecto_runtime::fire_events(character, action, from_seconds * rate, to_seconds * rate, record.loop != 0,
                               vecto_runtime::kNone, 1.0, event_threshold_, instance_->events());
}

void VectoCharacter::emit_events() {
    if (instance_ == nullptr || instance_->events().events().empty()) {
        return;
    }
    // Copy and drain first: a handler may advance, play or seek this node again.
    std::array<vecto_runtime::FiredEvent, vecto_runtime::EventBuffer::kEventCapacity> fired{};
    const auto events = instance_->events().events();
    const std::size_t count = events.size();
    std::copy(events.begin(), events.end(), fired.begin());
    if (instance_->events().overflowed()) {
        godot::UtilityFunctions::push_warning("VectoCharacter: more than ",
                                              static_cast<int>(vecto_runtime::EventBuffer::kEventCapacity),
                                              " events in one step; the rest were dropped.");
    }
    instance_->events().clear();
    // The character data stays alive while emitting: hold the resource.
    const godot::Ref<VectoCharacterData> held = character_;
    const vecto_runtime::Character& character = instance_->character();
    for (std::size_t index = 0; index < count; ++index) {
        emit_signal("event", string_of(vecto_runtime::event_name(character, fired[index])),
                    static_cast<int64_t>(fired[index].integer), static_cast<double>(fired[index].number),
                    string_of(vecto_runtime::event_text(character, fired[index])));
        if (instance_ == nullptr || &instance_->character() != &character) {
            return;  // a handler replaced the character
        }
    }
}

}  // namespace vecto_godot
