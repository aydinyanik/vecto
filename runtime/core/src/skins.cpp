// GAME-032: skins (runtime/spec/format.md, section 22 "Skins"): validation of SKNS and of
// Active Skin keys, the skins an instance shows, and the attachments and slot tints game code
// sets. A skin lists slots that hold a sequence attachment and the frame (drawing) each shows.

#include "validate.hpp"
#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime {

namespace {

// Active Skin track value while no track set it (Instance::skin_track_).
constexpr double kSkinUntracked = -2.0;
// attachment_override_ value of a slot game code did not set.
constexpr double kNoOverride = -3.0;

class SkinValidator final {
 public:
  SkinValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return skins() && frame_names() && keys() && features();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  bool text(const std::string& where, std::string_view field, std::uint32_t index) {
    if (index >= character_.string_count()) {
      return fail(where + ": " + std::string(field) + " is not a valid string index");
    }
    if (character_.string(index).empty()) {
      return fail(where + ": " + std::string(field) + " must not be empty");
    }
    return true;
  }

  // The sequence attachment slot `slot` holds by default, or nullptr.
  bool sequence_of(std::uint32_t slot, SequenceRecord& out) const noexcept {
    const SlotRecord record = character_.slot(slot);
    if (record.attachment == kNone || record.attachment >= character_.attachment_count()) {
      return false;
    }
    const AttachmentRecord attachment = character_.attachment(record.attachment);
    if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::sequence)) {
      return false;
    }
    out = character_.sequence(attachment.data);
    return true;
  }

  bool skins() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    std::vector<std::uint32_t> slots;
    std::uint32_t next_entry = 0;
    std::uint32_t setups = 0;
    for (std::uint32_t index = 0; index < character_.skin_set_count(); ++index) {
      const SkinSetRecord skin = character_.skin_set(index);
      const std::string where = "skin " + std::to_string(index);
      if (!text(where, "id", skin.id) || !text(where, "name", skin.name)) {
        return false;
      }
      ids.push_back(character_.string(skin.id));
      names.push_back(character_.string(skin.name));
      if (skin.setup > 1) {
        return fail(where + ": setup must be 0 or 1");
      }
      setups += skin.setup;
      if (skin.first_entry != next_entry ||
          static_cast<std::uint64_t>(skin.first_entry) + skin.entry_count > character_.skin_entry_count()) {
        return fail(where + ": entries must be the next unused entry records");
      }
      slots.clear();
      for (std::uint32_t entry = skin.first_entry; entry < skin.first_entry + skin.entry_count; ++entry) {
        const SkinEntryRecord record = character_.skin_entry(entry);
        const std::string at = where + " entry " + std::to_string(entry - skin.first_entry);
        SequenceRecord sequence{};
        if (record.slot >= character_.slot_count() || !sequence_of(record.slot, sequence)) {
          return fail(at + ": slot must be a slot that holds a sequence attachment");
        }
        if (record.frame != kNone && record.frame >= sequence.frame_count) {
          return fail(at + ": frame must be one of the slot's sequence frames or none");
        }
        slots.push_back(record.slot);
      }
      std::sort(slots.begin(), slots.end());
      if (std::adjacent_find(slots.begin(), slots.end()) != slots.end()) {
        return fail(where + ": names a slot twice");
      }
      next_entry += skin.entry_count;
    }
    if (next_entry != character_.skin_entry_count()) {
      return fail("SKNS holds entries that no skin uses");
    }
    if (setups > 1) {
      return fail("SKNS marks more than one setup skin");
    }
    for (auto* list : {&ids, &names}) {
      std::sort(list->begin(), list->end());
      if (std::adjacent_find(list->begin(), list->end()) != list->end()) {
        return fail(list == &ids ? "two skins share an id" : "two skins share a name");
      }
    }
    return true;
  }

  // Frame names: none, or one per sequence frame; the names of one sequence are unique.
  bool frame_names() {
    if (character_.frame_name_count() == 0) {
      return true;
    }
    if (character_.frame_name_count() != character_.sequence_frame_count()) {
      return fail("SKNS frame names must name every sequence frame, or none");
    }
    std::vector<std::string_view> names;
    for (std::uint32_t sequence = 0; sequence < character_.sequence_count(); ++sequence) {
      const SequenceRecord record = character_.sequence(sequence);
      names.clear();
      for (std::uint32_t frame = record.first_frame; frame < record.first_frame + record.frame_count; ++frame) {
        if (!text("frame name " + std::to_string(frame), "name", character_.frame_name(frame))) {
          return false;
        }
        names.push_back(character_.string(character_.frame_name(frame)));
      }
      std::sort(names.begin(), names.end());
      if (std::adjacent_find(names.begin(), names.end()) != names.end()) {
        return fail("sequence " + std::to_string(sequence) + ": two frames share a name");
      }
    }
    return true;
  }

  // active_skin keys hold -1 (no skin) or a whole skin index.
  bool keys() {
    const auto limit = static_cast<float>(character_.skin_set_count());
    for (std::uint32_t index = 0; index < character_.track_count(); ++index) {
      const TrackRecord track = character_.track(index);
      if (track.target_kind != kSkinTargetKind) {
        continue;
      }
      if (character_.skin_set_count() == 0) {
        return fail("track " + std::to_string(index) + ": active_skin tracks need a skin");
      }
      for (std::uint32_t key = track.first_key; key < track.first_key + track.key_count; ++key) {
        const float value = character_.key(key).value;
        const bool negative_zero = value == 0.0f && std::signbit(value);
        if (!std::isfinite(value) || value != std::floor(value) || value < -1 || value >= limit || negative_zero) {
          return fail("track " + std::to_string(index) + ": active_skin keys hold a skin index or -1");
        }
      }
    }
    return true;
  }

  bool features() {
    if (character_.skin_set_count() > 0 && (character_.required_features() & feature::skins) == 0) {
      return fail("the file uses feature skins but does not list it in required_features");
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
};

// The frame named `name` in the sequence attachment `slot` holds, or kNone.
std::uint32_t frame_named(const Character& character, std::uint32_t slot, std::string_view name) noexcept {
  const SlotRecord record = character.slot(slot);
  if (record.attachment == kNone || character.frame_name_count() == 0) {
    return kNone;
  }
  const AttachmentRecord attachment = character.attachment(record.attachment);
  if (attachment.kind != static_cast<std::uint32_t>(AttachmentKind::sequence)) {
    return kNone;
  }
  const SequenceRecord sequence = character.sequence(attachment.data);
  for (std::uint32_t frame = 0; frame < sequence.frame_count; ++frame) {
    if (character.string(character.frame_name(sequence.first_frame + frame)) == name) {
      return frame;
    }
  }
  return kNone;
}

}  // namespace

bool validate_skins(const Character& character, LoadStatus& status) {
  return SkinValidator(character, status).run();
}

void Instance::init_skins() {
  chosen_skins_.reserve(character_->skin_set_count());
  reset_skins();
  attachment_override_.assign(character_->slot_count(), kNoOverride);
  slot_tint_.assign(std::size_t(character_->slot_count()) * 4, 1.0);
  slot_override_count_ = 0;
}

std::uint32_t Instance::find_skin(std::string_view name) const noexcept {
  for (std::uint32_t index = 0; index < character_->skin_set_count(); ++index) {
    if (character_->string(character_->skin_set(index).name) == name) {
      return index;
    }
  }
  return kNone;
}

bool Instance::set_skin(std::string_view name) noexcept {
  if (name.empty()) {
    chosen_skins_.clear();
    return true;
  }
  const std::uint32_t skin = find_skin(name);
  if (skin == kNone) {
    return false;
  }
  chosen_skins_.clear();
  chosen_skins_.push_back(skin);
  return true;
}

bool Instance::add_skin(std::string_view name) noexcept {
  const std::uint32_t skin = find_skin(name);
  if (skin == kNone) {
    return false;
  }
  // Reapplying a skin moves it last, so that it wins the slots it shares.
  std::erase(chosen_skins_, skin);
  chosen_skins_.push_back(skin);
  return true;
}

void Instance::clear_skins() noexcept {
  chosen_skins_.clear();
}

void Instance::reset_skins() noexcept {
  chosen_skins_.clear();
  for (std::uint32_t index = 0; index < character_->skin_set_count(); ++index) {
    if (character_->skin_set(index).setup != 0) {
      chosen_skins_.push_back(index);
    }
  }
}

bool Instance::set_attachment(std::uint32_t slot, std::string_view drawing) noexcept {
  if (slot >= slots_.size()) {
    return false;
  }
  double value = -1.0;  // an empty name: nothing
  if (!drawing.empty()) {
    const std::uint32_t frame = frame_named(*character_, slot, drawing);
    if (frame == kNone) {
      return false;
    }
    value = static_cast<double>(frame);
  }
  if (attachment_override_[slot] == kNoOverride) {
    ++slot_override_count_;
  }
  attachment_override_[slot] = value;
  return true;
}

bool Instance::clear_attachment(std::uint32_t slot) noexcept {
  if (slot >= slots_.size()) {
    return false;
  }
  if (attachment_override_[slot] != kNoOverride) {
    attachment_override_[slot] = kNoOverride;
    --slot_override_count_;
  }
  return true;
}

bool Instance::set_slot_tint(std::uint32_t slot, double r, double g, double b, double a) noexcept {
  if (slot >= slots_.size()) {
    return false;
  }
  const double values[4] = {r, g, b, a};
  for (const double value : values) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  const bool had = slot_tint_[std::size_t(slot) * 4] != 1.0 || slot_tint_[std::size_t(slot) * 4 + 1] != 1.0 ||
                   slot_tint_[std::size_t(slot) * 4 + 2] != 1.0 || slot_tint_[std::size_t(slot) * 4 + 3] != 1.0;
  for (std::size_t channel = 0; channel < 4; ++channel) {
    slot_tint_[std::size_t(slot) * 4 + channel] = std::clamp(values[channel], 0.0, 1.0);
  }
  if (!had) {
    ++slot_override_count_;
  }
  return true;
}

bool Instance::clear_slot_tint(std::uint32_t slot) noexcept {
  if (slot >= slots_.size()) {
    return false;
  }
  const bool had = slot_tint_[std::size_t(slot) * 4] != 1.0 || slot_tint_[std::size_t(slot) * 4 + 1] != 1.0 ||
                   slot_tint_[std::size_t(slot) * 4 + 2] != 1.0 || slot_tint_[std::size_t(slot) * 4 + 3] != 1.0;
  if (had) {
    std::fill_n(slot_tint_.begin() + std::ptrdiff_t(slot) * 4, 4, 1.0);
    --slot_override_count_;
  }
  return true;
}

void Instance::apply_skins() noexcept {
  const auto apply = [this](std::uint32_t skin) noexcept {
    const SkinSetRecord record = character_->skin_set(skin);
    for (std::uint32_t entry = record.first_entry; entry < record.first_entry + record.entry_count; ++entry) {
      const SkinEntryRecord shown = character_->skin_entry(entry);
      SlotState& slot = slots_[shown.slot];
      slot.attachment = character_->slot(shown.slot).attachment;
      slot.sequence_frame = shown.frame == kNone ? -1.0 : static_cast<double>(shown.frame);
    }
  };
  if (skin_track_ != kSkinUntracked) {
    // The shown action keys Active Skin: its value decides (-1: no skin).
    if (skin_track_ >= 0.0 && skin_track_ < static_cast<double>(character_->skin_set_count())) {
      apply(static_cast<std::uint32_t>(skin_track_));
    }
  } else {
    for (const std::uint32_t skin : chosen_skins_) {
      apply(skin);
    }
  }
  if (slot_override_count_ == 0) {
    return;
  }
  for (std::uint32_t index = 0; index < slots_.size(); ++index) {
    SlotState& slot = slots_[index];
    if (attachment_override_[index] != kNoOverride) {
      slot.attachment = character_->slot(index).attachment;
      slot.sequence_frame = attachment_override_[index];
    }
    for (std::size_t channel = 0; channel < 4; ++channel) {
      slot.color[channel] *= slot_tint_[std::size_t(index) * 4 + channel];
    }
  }
}

}  // namespace vecto_runtime
