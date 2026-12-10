#include "appearance_quick_fields.hpp"
#include "../windows/mask_drop_target.hpp"
#include "../tablet_input.hpp"

#include "../numeric_field.hpp"
#include "../windows/appearance_drag_drop.hpp"
#include "../windows/appearance_quick_control.hpp"
#include "../windows/color_picker_widgets.hpp"
#include "../windows/component_animation_controls.hpp"
#include "../windows/mixed_value_widgets.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/slice005_controls.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/brush_properties.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/graph_effects.hpp"

#include <QtGui/QDrag>

#include <algorithm>
#include <memory>

namespace vecto_desktop {

using namespace vecto::ui::windows;

AppearanceQuickFields::AppearanceQuickFields(DesktopShell& shell, QWidget& window, QWidget& context, Callbacks callbacks)
    : QObject(&window), shell_(shell), editor_(shell.editor()), context_(&context),
      open_appearance_settings_(std::move(callbacks.open_appearance_settings)),
      set_stroke_target_(std::move(callbacks.set_stroke_target)),
      quick_color_edit_(editor_, [this](QString message) { show_status(message); },
          [this](const vecto::core::ActionResult& result) {
            if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
            canvas().submit_scene(); sync_panels();
          }) {
  auto begin_color_edit = [this] {
    return editor_.session.selection().primary && quick_color_edit_.begin("Set Fill Color");
  };
  auto preview_color = [this](vecto::core::Color color) {
    // A selected Set Appearance or Rasterize node: the colour of its own fill.
    if (const auto scope = node_scope()) {
      const auto* entries = editor_.session.document().appearance.appearance_entries(*scope);
      const auto fill = entries ? std::ranges::find(*entries, vecto::core::AppearanceEntryKind::fill,
                                                    &vecto::core::AppearanceEntry::kind) : decltype(entries->begin()){};
      if (!entries || fill == entries->end()) return;
      vecto::core::AppearanceProperties properties;
      properties.color = color;
      if (quick_color_edit_.check(editor_.appearance.set_appearance_properties({{*scope, fill->id}}, properties)))
        sync_panel_values();
      return;
    }
    if (quick_color_edit_.check(editor_.properties.stream_properties(
            {{std::string(vecto::core::kBaseFillColor), color}}))) sync_panel_values();
  };
  const auto report = [this](const vecto::core::ActionResult& result) {
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
  };
  auto commit_color = [this, report] {
    quick_color_edit_.commit(report);
    if (color_picker_ && fill_) color_picker_->rememberColor(fill_->color());
    sync_panels();
  };
  auto cancel_color = [this, report] {
    quick_color_edit_.cancel(report);
    canvas().submit_scene(); sync_panels();
  };
  color_picker_ = new ColorPickerPopover(
      {begin_color_edit, preview_color, commit_color, cancel_color}, &window);
  const auto active_entries = [this](vecto::core::AppearanceEntryKind kind) {
    std::vector<vecto::core::AppearanceEntrySelection> selections;
    // A selected Set Appearance or Rasterize node: its own fill or stroke, not the object's.
    if (const auto scope = node_scope()) {
      const auto* entries = editor_.session.document().appearance.appearance_entries(*scope);
      const auto found = entries ? std::ranges::find(*entries, kind, &vecto::core::AppearanceEntry::kind) : decltype(entries->begin()){};
      if (entries && found != entries->end()) selections.push_back({*scope, found->id});
      return selections;
    }
    for (const auto& id : editor_.session.selection().ordered) {
      const auto* appearance = Slice005Controls::editable_vector_appearance(editor_.session.document(), id);
      if (!appearance) continue;
      const auto found = std::ranges::find_if(appearance->base_entries,
          [kind](const auto& entry) { return entry.kind == kind; });
      if (found != appearance->base_entries.end()) {
        selections.push_back({{vecto::core::AppearanceOwnerKind::base, appearance->owner},
                              found->id});
      }
    }
    return selections;
  };
  const auto exposure_session = std::make_shared<vecto::application::ColorExposureSession>();
  const auto exposure_kind = std::make_shared<vecto::core::AppearanceEntryKind>(vecto::core::AppearanceEntryKind::fill);
  const auto refresh_picker_mixed = [this, exposure_kind] {
    const auto* control = *exposure_kind == vecto::core::AppearanceEntryKind::fill ? fill_ : stroke_;
    if (control) color_picker_->setMixedColor(control->property("vectoMixedColor").toBool());
  };
  const auto picker_keys = std::make_shared<ColorPickerAnimationBindings>(editor_, *color_picker_, QStringLiteral("Appearance Color"),
      [active_entries, exposure_kind] {
        std::vector<vecto::core::AnimationPropertyAddress> addresses;
        for (const auto& entry : active_entries(*exposure_kind)) addresses.push_back({entry.target.id,
            vecto::core::appearance_color_animation_property(entry.entry)});
        return addresses;
      }, [this, refresh_picker_mixed] { canvas().submit_scene(); sync_panels(); refresh_picker_mixed(); },
      [this](QString error) { shell_.show_warning(error); });
  const auto begin_exposure = [this, active_entries, exposure_session, picker_keys](vecto::core::AppearanceEntryKind kind) {
    std::vector<vecto::core::AnimationPropertyAddress> addresses;
    for (const auto& entry : active_entries(kind)) addresses.push_back({entry.target.id,
        vecto::core::appearance_color_animation_property(entry.entry)});
    exposure_session->begin(editor_, addresses);
    picker_keys->refresh();
  };
  const auto preview_exposure = [this, exposure_session, picker_keys, refresh_picker_mixed](double stops) {
    const auto result = exposure_session->preview(editor_, stops);
    if (!result.ok) { shell_.show_warning(QString::fromStdString(result.message)); return false; }
    canvas().submit_scene(); sync_panels();
    refresh_picker_mixed();
    picker_keys->refresh();
    return true;
  };
  const auto toggle_entries = [this, active_entries](
      vecto::core::AppearanceEntryKind kind, bool enabled) {
    const auto begun = editor_.session.begin_transaction(
        kind == vecto::core::AppearanceEntryKind::fill ? "Toggle Fills" : "Toggle Strokes");
    if (!begun.ok) return begun;
    const auto selections = active_entries(kind);
    if (!selections.empty()) {
      vecto::core::AppearanceProperties properties; properties.enabled = enabled;
      const auto edited = editor_.appearance.set_appearance_properties(selections, properties);
      if (!edited.ok) { (void)editor_.session.cancel_transaction(); return edited; }
    }
    if (const auto scope = node_scope(); scope && enabled && selections.empty()) {
      const auto added = editor_.appearance.add_appearance_entry(*scope, kind);
      if (!added.ok) { (void)editor_.session.cancel_transaction(); return added; }
    } else if (enabled && !scope) {
      for (const auto& id : editor_.session.selection().ordered) {
        const auto* appearance = Slice005Controls::editable_appearance(editor_.session.document(), id);
        if (!appearance) continue;
        const bool exists = std::ranges::any_of(appearance->base_entries,
            [kind](const auto& entry) { return entry.kind == kind; });
        if (exists) continue;
        const auto added = editor_.appearance.add_appearance_entry(
            {vecto::core::AppearanceOwnerKind::base, id}, kind);
        if (!added.ok) { (void)editor_.session.cancel_transaction(); return added; }
      }
    }
    return editor_.session.commit_transaction();
  };
  const auto begin_entry_color_edit = [this, active_entries](
      vecto::core::AppearanceEntryKind kind, std::string label) {
    const auto selections = active_entries(kind);
    if (selections.empty()) return false;
    if (!quick_color_edit_.begin(label)) return false;
    const auto& frame = editor_.session.evaluated_document();
    std::vector<vecto::core::AppearanceEntrySelection> disabled;
    for (const auto& selection : selections) {
      const auto* entries = frame.appearance.appearance_entries(selection.target);
      const auto found = entries
          ? std::ranges::find(*entries, selection.entry, &vecto::core::AppearanceEntry::id)
          : std::vector<vecto::core::AppearanceEntry>::const_iterator{};
      if (entries && found != entries->end() && !found->enabled)
        disabled.push_back(selection);
    }
    if (!disabled.empty()) {
      vecto::core::AppearanceProperties properties; properties.enabled = true;
      if (!quick_color_edit_.check(editor_.appearance.set_appearance_properties(disabled, properties)))
        return false;
    }
    return true;
  };
  const auto toggle_fill = [this, toggle_entries](bool enabled) {
    const auto result = toggle_entries(vecto::core::AppearanceEntryKind::fill, enabled);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else { canvas().submit_scene(); sync_panels(); }
  };
  const auto start_appearance_drag = [this](
      vecto::core::AppearanceEntryKind kind, QWidget& source) {
    if (editor_.session.transaction_active() || !editor_.session.selection().primary) return;
    const auto scope = node_scope();
    const vecto::core::AppearanceTarget target = scope ? *scope
        : vecto::core::AppearanceTarget{vecto::core::AppearanceOwnerKind::base, *editor_.session.selection().primary};
    const auto* entries = editor_.session.document().appearance.appearance_entries(target);
    if (!entries) return;
    const auto entry = std::ranges::find(*entries, kind, &vecto::core::AppearanceEntry::kind);
    if (entry == entries->end()) return;

    QDrag drag(&source);
    drag.setMimeData(make_appearance_drag_mime({target, entry->id}));
    const QPixmap preview = source.grab();
    if (!preview.isNull()) {
      drag.setPixmap(preview);
      drag.setHotSpot(source.mapFromGlobal(vecto::ui::TabletInput::cursor_position()));
    }
    drag.exec(Qt::CopyAction, Qt::CopyAction);
  };
  const auto begin_active_fill_edit = [begin_entry_color_edit] {
    return begin_entry_color_edit(vecto::core::AppearanceEntryKind::fill, "Set Fill Color");
  };
  fill_ = new AppearanceQuickControl(QStringLiteral("Fill"), false,
      {{begin_active_fill_edit, preview_color, commit_color, cancel_color,
        [this, begin_active_fill_edit, preview_color, commit_color, cancel_color, begin_exposure, preview_exposure,
         exposure_kind, picker_keys, exposure_session, refresh_picker_mixed] {
          *exposure_kind = vecto::core::AppearanceEntryKind::fill; set_stroke_target_(false); picker_keys->refresh();
          color_picker_->setDefaultValue(fill_->defaultValue()); refresh_picker_mixed();
          color_picker_->showBelow(fill_->colorAnchor(), fill_->color(),
              {begin_active_fill_edit, [preview_color, picker_keys, refresh_picker_mixed](vecto::core::Color color) {
                 preview_color(color); picker_keys->refresh(); refresh_picker_mixed();
               }, [exposure_session, commit_color] { exposure_session->clear(); commit_color(); },
               [exposure_session, cancel_color] { exposure_session->clear(); cancel_color(); },
               [begin_exposure] { begin_exposure(vecto::core::AppearanceEntryKind::fill); }, preview_exposure},
              QStringLiteral("Fill"));
        }},
       toggle_fill, [this] {
         open_appearance_settings_(*fill_, vecto::core::AppearanceEntryKind::fill);
       }, [start_appearance_drag](QWidget& source) {
         start_appearance_drag(vecto::core::AppearanceEntryKind::fill, source);
       }}, context_);
  fill_->setObjectName(QStringLiteral("ActiveFillQuickControl"));
  fill_color_key_ = authored_property_key(editor_, std::string(vecto::core::kBaseFillColor),
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, fill_, fill_);
  fill_->setLeadingWidget(fill_color_key_);
  const auto active_stroke = [active_entries]()
      -> std::optional<vecto::core::AppearanceEntrySelection> {
    const auto selections = active_entries(vecto::core::AppearanceEntryKind::stroke);
    return selections.empty() ? std::nullopt : std::optional{selections.front()};
  };
  struct StrokeSampleState {
    vecto::core::Document source;
    std::vector<vecto::core::AppearanceEntrySelection> targets;
  };
  const auto stroke_sample=std::make_shared<StrokeSampleState>();
  const auto begin_stroke_edit = [this,begin_entry_color_edit,active_entries,stroke_sample] {
    stroke_sample->source=editor_.session.displayed_document();
    stroke_sample->targets=active_entries(vecto::core::AppearanceEntryKind::stroke);
    return begin_entry_color_edit(vecto::core::AppearanceEntryKind::stroke,
                                   "Set Stroke Color");
  };
  auto preview_stroke = [this, stroke_sample](vecto::core::Color color) {
    const auto& selections = stroke_sample->targets;
    if (selections.empty()) return;
    vecto::core::AppearanceProperties properties; properties.color = color;
    if (!quick_color_edit_.check(editor_.appearance.set_appearance_properties(selections, properties))) return;
    sync_panel_values();
  };
  auto commit_stroke = [this, report] {
    quick_color_edit_.commit(report);
    if (color_picker_ && stroke_) color_picker_->rememberColor(stroke_->color());
    sync_panels();
  };
  const auto toggle_stroke = [this, toggle_entries](bool enabled) {
    const auto result = toggle_entries(vecto::core::AppearanceEntryKind::stroke, enabled);
    if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
    else { canvas().submit_scene(); sync_panels(); }
  };
  stroke_ = new AppearanceQuickControl(QStringLiteral("Stroke"), true,
      {{begin_stroke_edit, preview_stroke, commit_stroke, cancel_color,
        [this, begin_stroke_edit, preview_stroke, commit_stroke, cancel_color, begin_exposure, preview_exposure,
         exposure_kind, picker_keys, exposure_session, refresh_picker_mixed] {
          *exposure_kind = vecto::core::AppearanceEntryKind::stroke; set_stroke_target_(true); picker_keys->refresh();
          color_picker_->setDefaultValue(stroke_->defaultValue()); refresh_picker_mixed();
          color_picker_->showBelow(stroke_->colorAnchor(), stroke_->color(),
              {begin_stroke_edit, [preview_stroke, picker_keys, refresh_picker_mixed](vecto::core::Color color) {
                 preview_stroke(color); picker_keys->refresh(); refresh_picker_mixed();
               }, [exposure_session, commit_stroke] { exposure_session->clear(); commit_stroke(); },
               [exposure_session, cancel_color] { exposure_session->clear(); cancel_color(); },
               [begin_exposure] { begin_exposure(vecto::core::AppearanceEntryKind::stroke); }, preview_exposure},
              QStringLiteral("Stroke"));
         },[this,stroke_sample](QPoint global)->std::optional<bool> {
           const auto hit=canvas().stroke_settings_at_global(global);if(!hit)return std::nullopt;
           const auto find=[](const vecto::core::Document& document,const vecto::core::AppearanceEntrySelection& selection)->const vecto::core::AppearanceEntry* {
             const auto* entries=document.appearance.appearance_entries(selection.target);if(!entries)return nullptr;
             const auto entry=std::ranges::find(*entries,selection.entry,&vecto::core::AppearanceEntry::id);
             return entry==entries->end() ? nullptr:&*entry;
           };
           const auto* source=find(stroke_sample->source,*hit);if(!source)return std::nullopt;
           for(const auto& target:stroke_sample->targets) {
             const auto* original=find(editor_.session.document(),target);if(!original)continue;
             const auto result=editor_.appearance.set_appearance_properties({target},vecto::core::sampled_brush_properties(*source,*original));
             if(!result.ok) {shell_.show_warning(QString::fromStdString(result.message));return false;}
           }
           canvas().submit_scene();sync_panels();return true;
         }},
        toggle_stroke, [this] {
         open_appearance_settings_(*stroke_, vecto::core::AppearanceEntryKind::stroke);
       }, [start_appearance_drag](QWidget& source) {
         start_appearance_drag(vecto::core::AppearanceEntryKind::stroke, source);
       }}, context_);
  stroke_->setObjectName(QStringLiteral("ActiveStrokeQuickControl"));
  stroke_color_key_ = authored_property_key(editor_, std::string(vecto::core::kBaseStrokeColor),
      [this] { canvas().submit_scene(); sync_panels(); },
      [this](QString error) { shell_.show_warning(error); }, stroke_, stroke_);
  stroke_->setLeadingWidget(stroke_color_key_);
  for (auto* control : {fill_, stroke_}) {
    const auto kind = control == fill_ ? vecto::core::AppearanceEntryKind::fill : vecto::core::AppearanceEntryKind::stroke;
    control->swatchLink().configure(editor_, [active_entries, kind] {
      std::vector<vecto::core::AnimationPropertyAddress> addresses;
      for (const auto& entry : active_entries(kind)) addresses.push_back({entry.target.id,
          vecto::core::appearance_color_animation_property(entry.entry)});
      return addresses;
    }, [this] { canvas().submit_scene(); sync_panels(); }, [this](QString error) { shell_.show_warning(error); });
    control->swatchLink().attachFieldMenu(&control->colorAnchor());
    control->swatchLink().attachFieldDrop(control);
    // A Mask dropped from the Object Manager masks the shown object's Fill or Stroke.
    new vecto::ui::windows::MaskDropTarget(editor_, control,
        [this, kind](QPoint) -> std::optional<vecto::ui::windows::MaskDropEntry> {
          const auto& primary = editor_.session.selection().primary;
          // The chips show a selected node's fills: a Mask is not dropped on the object's by mistake.
          const auto* appearance = primary && !node_scope()
              ? Slice005Controls::editable_vector_appearance(editor_.session.document(), *primary) : nullptr;
          if (!appearance) return std::nullopt;
          const auto found = std::ranges::find_if(appearance->base_entries,
              [kind](const auto& entry) { return entry.kind == kind; });
          if (found == appearance->base_entries.end()) return std::nullopt;
          return vecto::ui::windows::MaskDropEntry{appearance->owner, found->id};
        }, [this] { canvas().submit_scene(); sync_panels(); }, [this](QString error) { shell_.show_warning(error); });
  }
  for(const auto& [control,kind]:std::initializer_list<std::pair<AppearanceQuickControl*,vecto::core::AppearanceEntryKind>>{
      {fill_,vecto::core::AppearanceEntryKind::fill},{stroke_,vecto::core::AppearanceEntryKind::stroke}}) {
    appearance_enabled_keys_.push_back(component_key(editor_,QStringLiteral("Appearance Enabled"),[active_entries,kind] {
      std::vector<vecto::core::AnimationPropertyAddress> result;
      for(const auto& entry:active_entries(kind)) result.push_back({entry.target.id,
        vecto::core::appearance_compositing_property(entry.entry,"enabled")});
      return result;
    },[this]{canvas().submit_scene(); sync_panels();},[this](QString error){show_status(error);},context_,&control->enabledAnchor()));
  }
  stroke_width_ = new vecto::ui::ScrubbableDoubleSpinBox(context_);
  stroke_width_->setObjectName(QStringLiteral("ActiveStrokeWidth"));
  stroke_width_->setFieldLabel(QStringLiteral("Width"));
  stroke_width_->setAccessibleName(QStringLiteral("Active Stroke width"));
  stroke_width_->setRange(0.0, 10000.0);
  stroke_width_->setDecimals(2);
  stroke_width_->setSingleStep(1.0);
  stroke_width_->setDefaultValue(3.0);
  stroke_width_->setRangeIndicatorVisible(true);
  stroke_width_key_=component_key(editor_,QStringLiteral("Stroke Width"),[active_entries] {
    std::vector<vecto::core::AnimationPropertyAddress> addresses;
    for(const auto& entry:active_entries(vecto::core::AppearanceEntryKind::stroke))
      addresses.push_back({entry.target.id,vecto::core::stroke_animation_property(entry.entry,"stroke_width")});
    return addresses;
  },[this]{canvas().submit_scene(); sync_panels();},[this](QString error){show_status(error);},context_,stroke_width_);
  stroke_width_row_=new ComponentKeyRow(stroke_width_,stroke_width_key_,context_);
  connect(stroke_width_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
          [this, active_stroke, active_entries](double width) {
    if (shell_.syncing()) return;
    if (!editor_.session.transaction_active()) {
      const auto begun = editor_.session.begin_transaction("Set Stroke Width");
      if (!begun.ok) { shell_.show_warning(QString::fromStdString(begun.message)); return; }
    }
    auto selected = active_stroke();
    if (!selected) {
      if (!editor_.session.selection().primary) { (void)editor_.session.cancel_transaction(); return; }
      const auto scope = node_scope();
      const auto added = editor_.appearance.add_appearance_entry(
          scope ? *scope : vecto::core::AppearanceTarget{vecto::core::AppearanceOwnerKind::base,
                                                         *editor_.session.selection().primary},
          vecto::core::AppearanceEntryKind::stroke);
      if (!added.ok) {
        (void)editor_.session.cancel_transaction();
        show_status(QString::fromStdString(added.message));
        return;
      }
      selected = active_stroke();
    }
    if (!selected) { (void)editor_.session.cancel_transaction(); return; }
    vecto::core::AppearanceProperties properties;
    properties.stroke_width = width;
    const auto selections = active_entries(vecto::core::AppearanceEntryKind::stroke);
    std::vector<vecto::core::AppearanceEntrySelection> disabled;
    for (const auto& entry : selections) {
      const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(entry.target);
      if (!entries) continue;
      const auto found = std::ranges::find(*entries, entry.entry, &vecto::core::AppearanceEntry::id);
      if (found != entries->end() && !found->enabled) disabled.push_back(entry);
    }
    auto edited = editor_.appearance.set_appearance_properties(selections, properties);
    // Width input enables an invisible Stroke, but must not rekey enabled companions.
    if (edited.ok && !disabled.empty()) {
      properties.enabled = true;
      edited = editor_.appearance.set_appearance_properties(disabled, properties);
    }
    if (!edited.ok) {
      (void)editor_.session.cancel_transaction();
      show_status(QString::fromStdString(edited.message));
      return;
    }
    canvas().submit_scene();
  });
  connect(stroke_width_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
    canvas().submit_scene(); sync_panels();
  });
  stroke_width_->setEditingCanceledCallback([this] {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    canvas().submit_scene(); sync_panels();
  });
}

std::optional<vecto::core::AppearanceTarget> AppearanceQuickFields::node_scope() const {
  const auto& effect = editor_.session.selected_effect();
  const auto& primary = editor_.session.selection().primary;
  // The node is the selected object's own, or sits inside a Node Group its graph places.
  if (!effect || !primary ||
      !vecto::core::graph_member_holder_shows_on(editor_.session.document(), effect->definition, *primary) ||
      !vecto::core::graph_appearance_member(editor_.session.document(), effect->definition, effect->effect))
    return std::nullopt;
  return vecto::core::AppearanceTarget{vecto::core::AppearanceOwnerKind::graph_node, effect->definition, effect->effect};
}

void AppearanceQuickFields::sync_values(const CommonProperty& common_property) {
  const vecto::core::AppearanceEntry* active_fill = nullptr;
  const vecto::core::AppearanceEntry* active_stroke = nullptr;
  vecto::core::Uuid appearance_owner;
  const auto& document = editor_.session.displayed_document();
  const auto& selection = editor_.session.selection();
  const auto* primary_appearance = selection.primary
      ? Slice005Controls::editable_vector_appearance(document, *selection.primary) : nullptr;
  if (!primary_appearance) {
    for (const auto& id : selection.ordered)
      if ((primary_appearance = Slice005Controls::editable_vector_appearance(document, id))) break;
  }
  // A selected Set Appearance or Rasterize node: the chips show and edit its fills and strokes.
  const auto scope = node_scope();
  const auto* shown_entries = scope ? document.appearance.appearance_entries(*scope)
      : primary_appearance ? &primary_appearance->base_entries : nullptr;
  if (scope) appearance_owner = scope->id;
  else if (primary_appearance) appearance_owner = primary_appearance->owner;
  if (shown_entries) {
    const auto fill = std::ranges::find(*shown_entries, vecto::core::AppearanceEntryKind::fill,
                                        &vecto::core::AppearanceEntry::kind);
    const auto stroke = std::ranges::find(*shown_entries, vecto::core::AppearanceEntryKind::stroke,
                                          &vecto::core::AppearanceEntry::kind);
    if (fill != shown_entries->end()) active_fill = &*fill;
    if (stroke != shown_entries->end()) active_stroke = &*stroke;
  }
  // The colour keys address the object's own fill and stroke.
  fill_color_key_->setVisible(!scope);
  stroke_color_key_->setVisible(!scope);
  if (active_fill) fill_->setColor(active_fill->color);
  if (active_stroke) stroke_->setColor(active_stroke->color);
  fill_->setMasked(active_fill && vecto::ui::windows::entry_masked(document, appearance_owner, active_fill->id));
  stroke_->setMasked(active_stroke && vecto::ui::windows::entry_masked(document, appearance_owner, active_stroke->id));
  const auto fill_color = scope ? std::optional<vecto::core::PropertyDescriptor>{} : common_property(vecto::core::kBaseFillColor);
  const auto stroke_color = scope ? std::optional<vecto::core::PropertyDescriptor>{} : common_property(vecto::core::kBaseStrokeColor);
  if (fill_color && fill_color->common_value)
    fill_->setColor(std::get<vecto::core::Color>(*fill_color->common_value));
  if (stroke_color && stroke_color->common_value)
    stroke_->setColor(std::get<vecto::core::Color>(*stroke_color->common_value));
  fill_color_key_->refresh(); stroke_color_key_->refresh(); stroke_width_key_->refresh();
  for(auto* key:appearance_enabled_keys_) key->refresh();
  fill_->setMixedColor(fill_color && fill_color->mixed);
  stroke_->setMixedColor(stroke_color && stroke_color->mixed);
  fill_->refreshSwatchLink(editor_); stroke_->refreshSwatchLink(editor_);
  fill_->showGradient(editor_, appearance_owner, active_fill); stroke_->showGradient(editor_, appearance_owner, active_stroke);
  const auto aggregate_entry_state = [&](vecto::core::AppearanceEntryKind kind) {
    std::optional<bool> common;
    bool exists = false;
    bool mixed = false;
    if (scope) {
      const auto* entry = kind == vecto::core::AppearanceEntryKind::fill ? active_fill : active_stroke;
      return std::pair{entry != nullptr, entry && entry->enabled ? Qt::Checked : Qt::Unchecked};
    }
    for (const auto& id : editor_.session.selection().ordered) {
      const auto* appearance = Slice005Controls::editable_vector_appearance(editor_.session.displayed_document(), id);
      if (!appearance) continue;
      const auto entry = std::ranges::find_if(appearance->base_entries,
          [kind](const auto& candidate) { return candidate.kind == kind; });
      if (entry == appearance->base_entries.end()) continue;
      exists = true;
      if (!common) common = entry->enabled;
      else if (*common != entry->enabled) mixed = true;
    }
    return std::pair{exists, mixed ? Qt::PartiallyChecked
        : common.value_or(false) ? Qt::Checked : Qt::Unchecked};
  };
  const auto [fill_exists, fill_state] = aggregate_entry_state(
      vecto::core::AppearanceEntryKind::fill);
  const auto [stroke_exists, stroke_state] = aggregate_entry_state(
      vecto::core::AppearanceEntryKind::stroke);
  fill_->setEntryState(fill_exists, fill_state);
  stroke_->setEntryState(stroke_exists, stroke_state);
  if (scope) {
    set_numeric_mixed(*stroke_width_, false, std::optional{active_stroke ? active_stroke->stroke_width : 0.0});
    return;
  }
  const auto stroke_width = common_property(vecto::core::kBaseStrokeWidth);
  set_numeric_mixed(*stroke_width_, stroke_width && stroke_width->mixed,
      stroke_width && stroke_width->common_value
          ? std::optional{std::get<double>(*stroke_width->common_value)}
          : std::optional{0.0});
}

void AppearanceQuickFields::sync_visibility(bool appearance_available, bool trail_only, bool text_selected,
                                            bool pencil_stroke_context, bool stroke_available) {
  fill_->setVisible(appearance_available && !trail_only);
  stroke_->setVisible(appearance_available || pencil_stroke_context);
  stroke_->setEnabled(stroke_available);
  stroke_width_->setVisible((appearance_available && !text_selected) || pencil_stroke_context);
  stroke_width_row_->setVisible((appearance_available && !text_selected) || pencil_stroke_context);
  stroke_width_row_->setEnabled(stroke_available);
}

int AppearanceQuickFields::place(int context_width, bool pencil_context, bool text_context) {
  const int appearance_x = 8;
  const int appearance_width = pencil_context ? 126 : text_context ? 98 : context_width < 708 ? 126 : 210;
  fill_->setCompactText(text_context); stroke_->setCompactText(text_context);
  fill_->setGeometry(appearance_x, 8, appearance_width, 48);
  const int stroke_x = pencil_context ? appearance_x : appearance_x + appearance_width + 6;
  stroke_->setGeometry(stroke_x, 8, appearance_width, 48);
  const int stroke_width_x = stroke_x + appearance_width + 12;
  stroke_width_row_->setGeometry(stroke_width_x, 15, 156, 34);
  return stroke_width_x + 166;
}

void AppearanceQuickFields::sync_panels() { shell_.sync_panels({}); }

void AppearanceQuickFields::sync_panel_values() { shell_.sync_panels({.value_preview = true}); }

}  // namespace vecto_desktop
