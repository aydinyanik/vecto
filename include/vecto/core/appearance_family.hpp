#pragma once
// Appearance family: object appearances and their entries (fills, strokes, materials, gradients and
// path gradients), style tags and style definitions.

#include "vecto/core/appearance_part.hpp"
#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "vecto/core/document_materials.hpp"

namespace vecto::core {

class Document;
struct AffineTransform;
struct AppearanceEntry;
enum class AppearanceEntryKind : std::uint8_t;
struct AppearanceEntrySelection;
struct AppearanceProperties;
struct AppearanceTarget;
struct ColorValueIntent;
using Color = ColorValueIntent;
struct FillIntent;
enum class FillMaterialType : std::uint8_t;
struct FreeformGradientPoint;
enum class GradientExtendMode : std::uint8_t;
struct GradientSample;
struct GradientStop;
enum class GradientStopArrangement : std::uint8_t;
enum class MappingSpace : std::uint8_t;
struct MaterialProperties;
struct ObjectAppearanceIntent;
struct PathGradientStopSelection;
struct StrokeIntent;
struct StyleDefinitionIntent;
struct StyleTagIntent;
struct AudioFxChain;
struct AudioCurveProbe;

// Document's appearance family, reached as `document.appearance`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class AppearanceFamily final {
public:
  explicit AppearanceFamily(Document& document) noexcept : document_(document) {}
  AppearanceFamily(const AppearanceFamily&) = delete;
  AppearanceFamily& operator=(const AppearanceFamily&) = delete;
  [[nodiscard]] const std::vector<ObjectAppearanceIntent> &
  appearances() const noexcept;
  [[nodiscard]] const std::vector<StyleTagIntent> &style_tags() const noexcept;
  [[nodiscard]] const std::vector<StyleDefinitionIntent> &
  style_definitions() const noexcept;
  [[nodiscard]] const ObjectAppearanceIntent *
  appearance_of(const Uuid &owner) const noexcept;
  [[nodiscard]] const StyleTagIntent *
  find_style_tag(const Uuid &id) const noexcept;
  [[nodiscard]] const StyleDefinitionIntent *
  find_style_definition(const Uuid &id) const noexcept;
  [[nodiscard]] const std::vector<AppearanceEntry> *
  appearance_entries(const AppearanceTarget &target) const noexcept;
  [[nodiscard]] std::size_t
  style_owner_count(const Uuid &definition) const noexcept;
  [[nodiscard]] std::vector<Uuid> style_owners(const Uuid &definition) const;
  // Canonical Slice 005 appearance commands. Every mutation is validated on a
  // candidate state and either commits in full or leaves the document intact.
  [[nodiscard]] Uuid
  add_appearance_entry(const AppearanceTarget &target, AppearanceEntryKind kind,
                       std::size_t index = static_cast<std::size_t>(-1),
                       AppearancePart part = AppearancePart::all);
  [[nodiscard]] Uuid
  duplicate_appearance_entry(const AppearanceTarget &target, const Uuid &entry,
                             std::size_t index = static_cast<std::size_t>(-1));
  [[nodiscard]] bool delete_appearance_entry(const AppearanceTarget &target,
                                             const Uuid &entry) noexcept;
  [[nodiscard]] bool move_appearance_entry(const AppearanceTarget &target,
                                           const Uuid &entry,
                                           std::size_t index) noexcept;
  // Applies an independent copy of one entry's complete authored settings to
  // the first matching base entry, creating it when needed. Target entry IDs
  // remain stable; copied child-stop IDs never alias the source. With `node`, the
  // entries are those of that Rasterize or Set Appearance node of the owner's graphs.
  [[nodiscard]] bool apply_appearance_entry(const Uuid &owner,
                                            const AppearanceEntry &source,
                                            const Uuid &node = {});
  [[nodiscard]] bool set_appearance_properties(
      const std::vector<AppearanceEntrySelection> &entries,
      const AppearanceProperties &properties) noexcept;
  [[nodiscard]] bool restore_brush_settings(const Document& source, const Document& preview,
      const AppearanceEntrySelection& target);
  [[nodiscard]] bool
  set_fill_material_type(const std::vector<AppearanceEntrySelection> &entries,
                         FillMaterialType type);
  [[nodiscard]] Uuid add_gradient_stop(const AppearanceEntrySelection &entry,
                                       double offset, Color color);
  [[nodiscard]] bool set_freeform_gradient_points(const AppearanceEntrySelection&,
      const std::vector<FreeformGradientPoint>&);
  [[nodiscard]] Uuid clone_freeform_gradient_point(const AppearanceEntrySelection&, const Uuid&);
  [[nodiscard]] bool delete_gradient_stop(const AppearanceEntrySelection &entry,
                                          const Uuid &stop) noexcept;
  [[nodiscard]] bool move_gradient_stop(const AppearanceEntrySelection &entry,
                                        const Uuid &stop,
                                        double offset) noexcept;
  [[nodiscard]] bool
  set_gradient_value(const std::vector<AppearanceEntrySelection>& entries,
                     const std::vector<GradientStop>& value, bool path = false);
  [[nodiscard]] bool
  set_gradient_stop_color(const AppearanceEntrySelection &entry,
                          const Uuid &stop, Color color) noexcept;
  [[nodiscard]] bool
  arrange_gradient_stops(const AppearanceEntrySelection &entry,
                         GradientStopArrangement arrangement);
  [[nodiscard]] bool
  set_sampled_gradient(const AppearanceEntrySelection &entry,
                       const std::vector<GradientSample> &samples,
                       std::size_t color_count);
  [[nodiscard]] bool
  set_gradient_sample_cleanup(const AppearanceEntrySelection &entry,
                              std::size_t color_count, bool path = false);
  [[nodiscard]] bool
  set_material_properties(const std::vector<AppearanceEntrySelection> &entries,
                          const MaterialProperties &properties) noexcept;
  [[nodiscard]] bool
  set_sdf_source(const std::vector<AppearanceEntrySelection> &entries,
                 std::optional<Uuid> source) noexcept;
  // Pattern fills reference a Pattern object; the reference is structural (not keyed).
  [[nodiscard]] bool
  set_pattern_source(const std::vector<AppearanceEntrySelection> &entries,
                     std::optional<Uuid> source) noexcept;
  [[nodiscard]] bool
  set_mapping_space(const std::vector<AppearanceEntrySelection> &entries,
                    MappingSpace space) noexcept;
  // Slice 009 Path Length Stroke material commands. Every target is validated
  // before mutation so compatible heterogeneous-selection edits are atomic.
  [[nodiscard]] bool
  set_path_length_material(const std::vector<AppearanceEntrySelection> &entries,
                           bool enabled, PathGradientMode initial_mode = PathGradientMode::along_curve);
  [[nodiscard]] bool
  set_path_gradient_mode(const std::vector<AppearanceEntrySelection> &entries,
                         PathGradientMode mode, bool create_if_missing = false);
  [[nodiscard]] bool set_path_gradient_properties(
      const std::vector<AppearanceEntrySelection>& entries, const MaterialProperties& properties);
  [[nodiscard]] Uuid
  add_path_gradient_stop(const AppearanceEntrySelection &entry, double position,
                         Color color);
  [[nodiscard]] bool delete_path_gradient_stops(
      const std::vector<PathGradientStopSelection> &stops) noexcept;
  [[nodiscard]] bool
  move_path_gradient_stops(const std::vector<PathGradientStopSelection> &stops,
                           double position) noexcept;
  [[nodiscard]] bool set_path_gradient_stop_colors(
      const std::vector<PathGradientStopSelection> &stops,
      Color color) noexcept;
  [[nodiscard]] bool reverse_path_gradients(
      const std::vector<AppearanceEntrySelection> &entries, std::optional<bool> value = std::nullopt) noexcept;
  [[nodiscard]] bool
  set_path_gradient_extend(const std::vector<AppearanceEntrySelection> &entries,
                           GradientExtendMode extend) noexcept;
  [[nodiscard]] bool
  set_path_gradient_mapping(const AppearanceEntrySelection &entry,
                            const AffineTransform &mapping) noexcept;
  [[nodiscard]] bool
  arrange_path_gradient_stops(const AppearanceEntrySelection &entry,
                              GradientStopArrangement arrangement);
  [[nodiscard]] bool
  set_sampled_path_gradient(const AppearanceEntrySelection &entry,
                            const std::vector<GradientSample> &samples,
                            std::size_t color_count);
  [[nodiscard]] Uuid
  add_style_tag(const Uuid &owner,
                std::size_t index = static_cast<std::size_t>(-1));
  [[nodiscard]] bool move_style_tag(const Uuid &tag, const Uuid &owner,
                                    std::size_t index);
  [[nodiscard]] Uuid
  copy_style_tag(const Uuid &tag, const Uuid &owner,
                 std::size_t index = static_cast<std::size_t>(-1));
  [[nodiscard]] Uuid
  link_style_tag(const Uuid &tag, const Uuid &owner,
                 std::size_t index = static_cast<std::size_t>(-1));
  [[nodiscard]] bool make_style_unique(const Uuid &tag) noexcept;
  [[nodiscard]] Uuid add_audio_chain(const Uuid& owner);
  [[nodiscard]] bool set_audio_chain(const Uuid& definition, AudioFxChain chain);
  [[nodiscard]] bool rename_audio_chain(const Uuid& tag, std::string name);
  [[nodiscard]] bool delete_style_tag(const Uuid &tag) noexcept;
  [[nodiscard]] bool set_style_tag_enabled(const Uuid &tag,
                                           bool enabled) noexcept;
  [[nodiscard]] ObjectAppearanceIntent* mutable_appearance_of(const Uuid& owner);
  [[nodiscard]] std::vector<AppearanceEntry>* mutable_appearance_entries(const AppearanceTarget& target);

  void migrate_legacy_appearances();
  void add_default_appearance(const Uuid &owner, const FillIntent &fill,
                              bool enabled = true);
  void add_default_appearance(const Uuid &owner, const StrokeIntent &stroke,
                              bool enabled = true);
private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  void erase_appearances(const std::vector<Uuid> &owners) noexcept;
  Document& document_;
};

}  // namespace vecto::core
