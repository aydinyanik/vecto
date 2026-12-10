#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtCore/QPointer>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QToolButton;
class QTreeWidgetItem;

namespace vecto::ui::windows {
class FieldLayerTree;
// The element list's group rows carry this item data (true).
inline constexpr int kLensFlareGroupRole = Qt::UserRole + 1;
// A Lens Designer library drag: the element kind token (lens_flare_element_kind_names),
// or "textured:<texture name>" for a Textured element of a library texture (LF-5).
inline constexpr const char* kLensFlareElementKindMime = "application/x-vecto-lens-flare-element-kind";
inline constexpr std::string_view kLensFlareTexturedToken = "textured:";
class GradientRampControl;

// One selected Lens Flare FX as the inspector sees it (displayed, sampled values).
struct LensFlareTarget final {
  core::EffectSelection selection;
  core::LensFlareSettings settings;
  std::optional<core::Uuid> light;
  std::optional<core::Uuid> dirt_image;
  std::vector<core::LensFlareOccluder> occluders;
  std::vector<core::Uuid> field_layers;  // the FX's Field layers: its Field occluders
};

// The Lens Flare Elements section: the ordered element list (enable, Solo in the
// Lens Designer, rename, drag reorder, add, duplicate, remove) with its groups
// (Group Selected, Ungroup, drag in and out; lens_flare_element_groups.cpp) and
// the selected element's or
// group's attributes. Selected FX edit the element (group) at the same ordinal; FX
// with different element counts edit the light and look only. Edits run through
// the page's gesture. The inspector and the Lens Designer show the same controls.
class LensFlareElementControls final : public QWidget {
 public:
  struct Host final {
    std::function<std::vector<LensFlareTarget>()> targets;
    std::function<bool()> begin;
    std::function<bool(const core::EffectProperties&)> stream;
    std::function<void(const core::EffectProperties&)> apply;
    std::function<bool(const core::ActionResult&)> check;
    std::function<void()> commit, cancel, changed, previewed;
    std::function<void(QString)> failed;
    // Double-clicking an element opens the Lens Designer (empty: no action).
    std::function<void()> edit_lens;
    // The tallest the element list grows before it scrolls.
    int list_height{260};
    // Rows carry a Solo toggle (the Lens Designer, whose preview Solo isolates);
    // the inspector has nothing Solo could show, so its rows leave it out.
    bool solo{};
  };
  LensFlareElementControls(core::EditorServices&, Host, QWidget* parent = nullptr);
  ~LensFlareElementControls() override;
  // Rebuilds the rows when the element structure changed and the attributes when
  // the selection changed (a new selection only moves the current row), then values.
  void refresh(const std::vector<LensFlareTarget>&);
  void refresh_values(const std::vector<LensFlareTarget>&);
  // Selects an element or a group of the first selected FX; false when absent.
  bool select(const core::Uuid& component);
  // Adds a new element of `kind` (the Add menu, the Lens Designer library) before
  // `before` (end: after `group`'s last member, or last) in `group`, and selects it. A
  // Textured element starts with the library texture `texture`.
  void add_element(core::LensFlareElementKind kind, const std::optional<core::Uuid>& before = {},
                   const std::optional<core::Uuid>& group = {}, std::int32_t texture = 0);
  void cancel_editing();

 private:
  using E = core::LensFlareElement;
  using G = core::LensFlareGroup;
  [[nodiscard]] const E* selected(const LensFlareTarget&) const;
  [[nodiscard]] const G* selected_group(const LensFlareTarget&) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> element_addresses(
      const std::optional<core::Uuid>& element, std::string_view field) const;
  [[nodiscard]] core::EffectProperties element_patch(const std::function<void(core::LensFlareElementPatch&)>&) const;
  [[nodiscard]] core::EffectProperties patch_for(
      const core::Uuid& element, const std::function<void(core::LensFlareElementPatch&)>&) const;
  // The selected ramp stop's counterpart in `element` (same ordinal); empty when none.
  [[nodiscard]] core::Uuid mapped_stop(const E& element) const;
  [[nodiscard]] bool compatible(const std::vector<LensFlareTarget>&) const;
  // The rows (when the list changed) and the selection's attributes (when it changed).
  void rebuild_list(const std::vector<LensFlareTarget>&);
  void rebuild_attributes(const std::vector<LensFlareTarget>&);
  // Moves the list's current row to the selection without rebuilding the rows.
  void show_current_row();
  void build_list(QVBoxLayout&, const LensFlareTarget&);
  void build_attributes(QVBoxLayout&, const E&);
  // `default_value` is the element kind's own default (reset); `kind_label` the kind's
  // name for the field (lens_flare_element_label; empty: the table's).
  QWidget* number(const core::LensFlareElementProperty&, double default_value, std::string_view kind_label);
  QWidget* integer(const core::LensFlareElementInteger&);
  // Color for Glow/Streak/Ghost Chain, Tint for Lens Dirt: the same `color` channel.
  QWidget* color(const QString& label);
  // The colour ramp with the kind's reset value and an optional caption above it.
  QWidget* ramp(std::vector<core::GradientStop> default_stops, const QString& caption);
  // A fold of attributes (lens_flare_element_attributes.cpp), open by default; a
  // rebuild keeps how the user left it.
  QVBoxLayout* fold(QVBoxLayout&, const QString& title);
  // Use Lens Aperture and the response curves (lens_flare_element_response.cpp).
  QWidget* aperture_toggle();
  QWidget* face_light_toggle();
  // Textured (LF-5): the library Texture (thumbnails) and the document Image that
  // replaces it; inside ghosts (LF-7) with None first.
  QWidget* texture_choice(bool with_none);
  QWidget* texture_image();
  QWidget* response();
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> curve_point_addresses(
      const std::vector<core::Uuid>& selected_points) const;
  void edit_list(const std::function<void(std::vector<E>&)>&);
  // Groups (lens_flare_element_groups.cpp).
  [[nodiscard]] bool groups_compatible(const std::vector<LensFlareTarget>&) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> group_addresses(
      const std::optional<core::Uuid>& group, std::string_view field) const;
  [[nodiscard]] core::EffectProperties group_patch(
      const core::Uuid& group, const std::function<void(core::LensFlareGroupPatch&)>&) const;
  // Replaces the elements and groups of the first FX (Group Selected, Ungroup, drag).
  void edit_structure(const std::function<bool(core::LensFlareSettings&)>&);
  QTreeWidgetItem* group_row(FieldLayerTree&, const G&, std::size_t index);
  // Empty unless the host shows Solo (the Lens Designer).
  QToolButton* solo_button(const core::Uuid& component, const QString& name);
  // A row's family icon (an element kind, a group's folder): not a control, so a
  // click, drag or double-click on it reaches the row under it.
  static QToolButton* row_icon(QStringView icon, const QString& label);
  void build_group_attributes(QVBoxLayout&, const G&);
  QWidget* group_number(const core::LensFlareGroupProperty&);
  QWidget* group_tint();
  void group_selected();
  void ungroup_selected();
  // The element order and group membership the list shows after a drag.
  void apply_tree();
  void preview_color(const std::function<core::Uuid(const E&)>& stop, std::string_view field, core::Color, bool rgb_only);

  core::EditorServices& editor_;
  Host host_;
  QVBoxLayout* layout_{};
  // The list (tools and rows) and the selected element's or group's attributes.
  QPointer<QWidget> list_content_, content_;
  AuthoredControlBindings list_bindings_, bindings_;
  std::optional<core::Uuid> selected_;
  std::optional<core::Uuid> selected_group_;
  std::optional<core::Uuid> selected_stop_;
  // The attribute folds the user opened or closed, by title (kept across rebuilds).
  std::map<QString, bool> folds_;
  std::vector<core::Uuid> collapsed_groups_;  // transient view state
  // The response curve the editor shows (transient) and the flat curve it starts from.
  std::size_t response_curve_{};
  std::vector<core::SplineProfilePoint> flat_curve_;
  std::vector<std::string> list_structure_, structure_;
  bool refreshing_{};
  FieldLayerTree* tree_{};
  std::vector<std::function<void(const std::vector<LensFlareTarget>&)>> list_updates_, updates_;
  std::vector<CompactAppearanceColorControl*> colors_;
};
} // namespace vecto::ui::windows
