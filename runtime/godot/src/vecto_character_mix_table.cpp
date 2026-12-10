// GAME-050: the Mixing group of VectoCharacter (vecto_character.hpp, the GAME-050 block).
//
// Default Mix Time and the Mix Times rows are kept on the node, so the scene saves them and a
// reimport never touches them. Whenever the node gets a new runtime instance (first load,
// assigning or reimporting the character: the mixer starts empty then) and whenever a row
// changes, the node gives them to the mixer through the existing crossfade table
// (vecto_runtime::Mixer::set_default_mix and set_mix), as set_default_mix_time and
// set_mix_time would. The mixer itself is unchanged.
//
// Rows are the dynamic properties mix_<i>/from, mix_<i>/to and mix_<i>/time, listed by
// _get_property_list after the mix_count property, which carries PROPERTY_USAGE_ARRAY: the
// inspector shows them in its array editor (as OptionButton's Items).
#include "vecto_character.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/char_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>

namespace vecto_godot {

namespace {

using vecto_runtime::kNone;

constexpr const char* kRowPrefix = "mix_";
constexpr int64_t kMaxRows = 4096;
constexpr const char* kTimeHint = "0,10,0.01,or_greater,suffix:s";

std::string utf8_of(const godot::String& text) {
    const godot::CharString utf8 = text.utf8();
    return std::string(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
}

godot::String text_of(std::string_view text) {
    return godot::String::utf8(text.data(), static_cast<int64_t>(text.size()));
}

// The mixer's rule for a default mix time: finite and above 0, otherwise 0.
double clean_mix_time(double seconds) {
    return std::isfinite(seconds) && seconds > 0.0 ? seconds : 0.0;
}

// "mix_<index>/<field>" -> index and field; false for any other name.
bool parse_row(const godot::StringName& name, int64_t& index, godot::String& field) {
    const godot::String text(name);
    if (!text.begins_with(kRowPrefix)) {
        return false;
    }
    const int64_t slash = text.find("/");
    if (slash < 0) {
        return false;
    }
    const int64_t prefix = static_cast<int64_t>(std::char_traits<char>::length(kRowPrefix));
    const godot::String number = text.substr(prefix, slash - prefix);
    if (!number.is_valid_int()) {
        return false;
    }
    index = number.to_int();
    field = text.substr(slash + 1);
    return index >= 0 && index < kMaxRows && (field == "from" || field == "to" || field == "time");
}

}  // namespace

godot::String VectoCharacter::choice_hint(const godot::PackedStringArray& names, const godot::String& kept) {
    godot::PackedStringArray choices;
    choices.push_back(godot::String());
    choices.append_array(names);
    if (!kept.is_empty() && !names.has(kept)) {
        choices.push_back(kept);
    }
    return godot::String(",").join(choices);
}

godot::PackedStringArray VectoCharacter::skin_set_names() const {
    godot::PackedStringArray names;
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr) {
        return names;
    }
    for (std::uint32_t skin = 0; skin < character->skin_set_count(); ++skin) {
        names.push_back(text_of(character->string(character->skin_set(skin).name)));
    }
    return names;
}

double VectoCharacter::action_length(const godot::String& action) const {
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr || action.is_empty()) {
        return -1.0;
    }
    const std::uint32_t index = character->find_action(utf8_of(action));
    if (index == kNone) {
        return -1.0;
    }
    const vecto_runtime::ActionRecord record = character->action(index);
    const double rate = record.frame_rate > 0.0f ? static_cast<double>(record.frame_rate) : 1.0;
    return static_cast<double>(record.duration) / rate;
}

bool VectoCharacter::mix_table_in_use() const {
    return !mixes_.empty() || default_mix_time_ > 0.0;
}

void VectoCharacter::apply_mix_table() {
    if (!instance_) {
        return;
    }
    vecto_runtime::Mixer& mixer = instance_->mixer();
    // The pairs an earlier version of the rows gave; a negative time removes an entry.
    for (const auto& [from, to] : applied_mixes_) {
        mixer.set_mix(from, to, -1.0);
    }
    applied_mixes_.clear();
    mixer.set_default_mix(default_mix_time_);
    const vecto_runtime::Character& character = instance_->character();
    for (const MixRow& row : mixes_) {
        const std::uint32_t from = row.from.is_empty() ? kNone : character.find_action(utf8_of(row.from));
        const std::uint32_t to = row.to.is_empty() ? kNone : character.find_action(utf8_of(row.to));
        if ((!row.from.is_empty() && from == kNone) || (!row.to.is_empty() && to == kNone)) {
            continue;  // a configuration warning names the row
        }
        // In order, so a later row wins on a repeated pair.
        mixer.set_mix(from, to, row.seconds);
        applied_mixes_.emplace_back(from, to);
    }
}

void VectoCharacter::set_default_mix_time(double seconds) {
    const double cleaned = clean_mix_time(seconds);
    if (cleaned == default_mix_time_ && (!instance_ || instance_->mixer().default_mix() == cleaned)) {
        return;
    }
    default_mix_time_ = cleaned;
    if (ensure_instance()) {
        instance_->mixer().set_default_mix(cleaned);
    }
}

double VectoCharacter::get_default_mix_time() const {
    return default_mix_time_;
}

void VectoCharacter::set_mix_count(int count) {
    const std::size_t size = static_cast<std::size_t>(std::clamp<int64_t>(count, 0, kMaxRows));
    if (size == mixes_.size()) {
        return;
    }
    mixes_.resize(size);
    apply_mix_table();
#ifdef DEBUG_ENABLED
    update_configuration_warnings();
#endif
    notify_property_list_changed();
}

int VectoCharacter::get_mix_count() const {
    return static_cast<int>(mixes_.size());
}

bool VectoCharacter::set_mix_row(const godot::StringName& name, const godot::Variant& value) {
    int64_t index = 0;
    godot::String field;
    if (!parse_row(name, index, field)) {
        return false;
    }
    if (static_cast<std::size_t>(index) >= mixes_.size()) {
        // A scene file lists mix_count first; a row beyond it still keeps its values.
        mixes_.resize(static_cast<std::size_t>(index) + 1);
        notify_property_list_changed();
    }
    MixRow& row = mixes_[static_cast<std::size_t>(index)];
    if (field == "from") {
        row.from = value;
    } else if (field == "to") {
        row.to = value;
    } else {
        row.seconds = value;
    }
    apply_mix_table();
#ifdef DEBUG_ENABLED
    update_configuration_warnings();
#endif
    return true;
}

bool VectoCharacter::get_mix_row(const godot::StringName& name, godot::Variant& value) const {
    int64_t index = 0;
    godot::String field;
    if (!parse_row(name, index, field) || static_cast<std::size_t>(index) >= mixes_.size()) {
        return false;
    }
    const MixRow& row = mixes_[static_cast<std::size_t>(index)];
    if (field == "from") {
        value = row.from;
    } else if (field == "to") {
        value = row.to;
    } else {
        value = row.seconds;
    }
    return true;
}

void VectoCharacter::append_mix_rows(godot::List<godot::PropertyInfo>* list) const {
    const godot::PackedStringArray actions =
        character_.is_valid() ? character_->get_action_names() : godot::PackedStringArray();
    for (std::size_t index = 0; index < mixes_.size(); ++index) {
        const MixRow& row = mixes_[index];
        const godot::String path = godot::String(kRowPrefix) + godot::String::num_int64(static_cast<int64_t>(index)) +
                                   godot::String("/");
        list->push_back(godot::PropertyInfo(godot::Variant::STRING, path + godot::String("from"), godot::PROPERTY_HINT_ENUM,
                                            choice_hint(actions, row.from)));
        list->push_back(godot::PropertyInfo(godot::Variant::STRING, path + godot::String("to"), godot::PROPERTY_HINT_ENUM,
                                            choice_hint(actions, row.to)));
        list->push_back(godot::PropertyInfo(godot::Variant::FLOAT, path + godot::String("time"), godot::PROPERTY_HINT_RANGE, kTimeHint));
    }
}

#ifdef DEBUG_ENABLED
// Rows naming an Action the file does not have keep their text and are named here.
void VectoCharacter::append_configuration_warnings(godot::PackedStringArray& warnings) const {
    const vecto_runtime::Character* character = character_.is_valid() ? character_->character() : nullptr;
    if (character == nullptr) {
        return;
    }
    for (std::size_t index = 0; index < mixes_.size(); ++index) {
        for (const godot::String* name : {&mixes_[index].from, &mixes_[index].to}) {
            if (!name->is_empty() && character->find_action(utf8_of(*name)) == kNone) {
                warnings.push_back(godot::String("Mix Times row ") + godot::String::num_int64(static_cast<int64_t>(index) + 1) +
                                   godot::String(": no Action '") + *name + godot::String("'."));
            }
        }
    }
}
#endif

}  // namespace vecto_godot
