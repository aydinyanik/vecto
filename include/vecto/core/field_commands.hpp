#pragma once
// Field and effector commands: effectors, fields and field layers, assignments, selection sets,
// profiles, Sound audio and beat maps, and paint fields.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `fields`; borrows the owning Editor, which outlives it.
class FieldCommands final {
 public:
  explicit FieldCommands(EditorCore& editor) noexcept : editor_(editor) {}
  FieldCommands(const FieldCommands&) = delete;
  FieldCommands& operator=(const FieldCommands&) = delete;
  // Painting replaces a Paint Field's grid while a transaction is open; commit
  // once per stroke so each stroke is one undo step.
  ActionResult stream_paint_field_grid(const Uuid& field, PaintFieldGrid grid);
  // Clears the painted values of the listed Paint Fields as one undo step.
  ActionResult clear_paint_fields(const std::vector<Uuid>& fields);
  ActionResult stream_field_profile(const Uuid& field, std::string_view profile,
                                    std::vector<SplineProfilePoint> points);
  ActionResult set_node_profiles(const std::vector<Uuid>& targets, std::string_view profile,
                                 const std::vector<SplineProfilePoint>& points, bool replace_values = false);
  // Color over Life of Emitters and Groups, or Color along Trail of Trails (`trail`).
  ActionResult set_particle_look_gradient(const std::vector<Uuid>& targets,
      const std::vector<GradientStop>& stops, bool replace_values = false, bool trail = false);
  ActionResult set_field_profile(const Uuid& field, std::string_view profile,
                                 std::vector<SplineProfilePoint> points);
  ActionResult stream_effector_profile(const Uuid& effector, std::string_view profile,
                                       std::vector<SplineProfilePoint> points);
  ActionResult set_effector_profile(const Uuid& effector, std::string_view profile,
                                    std::vector<SplineProfilePoint> points);
  void publish_sound_audio(std::string, std::shared_ptr<const SoundAudioData>);
  ActionResult edit_sound_beat_map(const SoundBeatMapEdit&);
  ActionResult edit_sound_beat_grid(const SoundBeatGridEdit&);
  ActionResult set_sound_audio_source(const std::vector<Uuid>& owners, const PreparedSoundAudio&);
  ActionResult drop_field_object(const Uuid& source, std::vector<FieldLayerInsertion> destinations,
                                 std::vector<std::string> targets = {"*"});
  ActionResult set_field_layer_lists(std::vector<std::pair<Uuid, std::vector<FieldAssignment>>> lists);
  ActionResult set_field_assignments(const Uuid& owner,
                                     std::vector<FieldAssignment> assignments);
  // Replaces each modifier's (or Selection Set Field's) Input as one undo step. Changed
  // Enabled/Operation/Invert/Unselected/Contour Match values key an enabled track
  // or, with Auto Key, a new one; removed rows lose their tracks.
  ActionResult set_modifier_inputs(std::vector<std::pair<Uuid, ModifierInput>> inputs);
  ActionResult set_effector_assignments(const Uuid& generator,
                                        std::vector<EffectorAssignment> assignments);
  ActionResult create_field(FieldKind kind,
                            CreationMode mode = CreationMode::normal,
                            std::vector<std::string> targets = {"*"},
                            std::vector<std::pair<Uuid, Uuid>> layer_parents = {},
                             std::vector<Uuid> assignment_owners = {});
  ActionResult create_effector(EffectorKind kind,
                               CreationMode mode = CreationMode::normal);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
