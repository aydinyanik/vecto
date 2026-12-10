// GAME-061: nothing runs when nothing changed (docs/plans/game-character-runtime.md,
// section 8; runtime/spec/format.md is not affected). Everything a pose does after the final
// world transforms (Live Mesh solve, corrections, skinning, In Front order, vertex output)
// reads only the character, the world and carried frames of every node, every slot's
// sampled state, the In Front values and the deformation mode. pose() collects exactly
// these into a key; when the key equals the one of the output `out` already holds, that
// output is current and none of it runs. The test is exact (bitwise), so a pose that skips
// gives the same bits as one that runs.

#include "vecto_runtime/instance.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace vecto_runtime {

namespace {

// Stamps of written outputs, unique in the process, so that an output another Instance
// wrote into the same Pose is never taken for this one's.
std::atomic<std::uint64_t> next_output_stamp{1};

constexpr std::size_t kNodeValues = 12;  // joint and carried frame
constexpr std::size_t kSlotValues = 7;   // attachment, color, visible, sequence frame

}  // namespace

void Instance::init_sleep() {
  std::size_t size = std::size_t(character_->node_count()) * kNodeValues +
                     std::size_t(character_->slot_count()) * kSlotValues + 1;
  if (character_->solve_mesh_count() > 0) {
    size += character_->node_count();  // In Front orders Live Mesh triangles
  }
  if (character_->draw_order_count() > 0) {
    size += character_->slot_count();  // GAME-035: the slot order after Draw Order
  }
  sleep_key_.assign(size, 0.0);
  sleep_next_.assign(size, 0.0);
  // The skinning scratch (skinning.cpp), sized here with the other GAME-061 state.
  std::uint32_t largest_skin = 0;
  for (std::uint32_t skin = 0; skin < character_->skin_count(); ++skin) {
    largest_skin = std::max(largest_skin, character_->skin(skin).bone_count);
  }
  skin_binds_.resize(largest_skin);
}

bool Instance::output_current(const Pose& out) noexcept {
  double* key = sleep_next_.data();
  for (std::uint32_t node = 0; node < nodes_.size(); ++node) {
    std::memcpy(key, &joint_[node], sizeof(Matrix));
    std::memcpy(key + 6, &carried_[node], sizeof(Matrix));
    key += kNodeValues;
  }
  for (const SlotState& slot : slots_) {
    key[0] = slot.attachment == kNone ? -1.0 : static_cast<double>(slot.attachment);
    key[1] = slot.color[0];
    key[2] = slot.color[1];
    key[3] = slot.color[2];
    key[4] = slot.color[3];
    key[5] = slot.visible ? 1.0 : 0.0;
    key[6] = slot.sequence_frame;
    key += kSlotValues;
  }
  if (character_->solve_mesh_count() > 0) {
    for (std::uint32_t node = 0; node < nodes_.size(); ++node) {
      *key++ = mesh_order_.in_front(node);
    }
  }
  if (character_->draw_order_count() > 0) {
    for (const std::uint32_t slot : draw_order_.order()) {  // GAME-035
      *key++ = static_cast<double>(slot);
    }
  }
  *key = static_cast<double>(deformation_);

  const bool same = sleep_pose_ == &out && sleep_stamp_ != 0 && out.stamp_ == sleep_stamp_ &&
                    out.vertices_.size() == sleep_sizes_[0] && out.indices_.size() == sleep_sizes_[1] &&
                    out.draws_.size() == sleep_sizes_[2] &&
                    std::memcmp(sleep_key_.data(), sleep_next_.data(), sleep_key_.size() * sizeof(double)) == 0;
  if (!same) {
    std::swap(sleep_key_, sleep_next_);  // the key of the output written next
  }
  last_pose_changed_ = !same;
  return same;
}

void Instance::output_written(Pose& out) noexcept {
  out.stamp_ = next_output_stamp.fetch_add(1, std::memory_order_relaxed);
  sleep_pose_ = &out;
  sleep_stamp_ = out.stamp_;
  sleep_sizes_[0] = out.vertices_.size();
  sleep_sizes_[1] = out.indices_.size();
  sleep_sizes_[2] = out.draws_.size();
  ++work_.outputs;
}

}  // namespace vecto_runtime
