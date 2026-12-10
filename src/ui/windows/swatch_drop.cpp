#include "swatch_drop.hpp"
#include "asset_drag_drop.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "appearance_drag_drop.hpp"
#include "swatch_link_ui.hpp"
#include "ui_icons.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <QtCore/QMimeData>
#include <QtCore/QRect>
#include <QtGui/QDropEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QWidget>

#include <algorithm>

namespace vecto::ui::windows {

bool handle_material_drop(core::EditorServices& editor, QDropEvent* event,
    const std::vector<core::Uuid>& targets, bool tags, bool commit,
    const std::function<void()>& changed, const std::function<void(QString)>& failed) {
  if (!event->mimeData()->hasFormat(kMaterialMime)) return false;
  const core::Uuid id{event->mimeData()->data(kMaterialMime).toStdString()};
  // A Material object links like a document material (procedural-materials.md 9).
  if (!core::material_link_target(editor.session.document(), id) || targets.empty()) {
    event->ignore();
    if (commit) failed(QStringLiteral("Drop a document Material or a Material object onto an object or Material tag."));
    return true;
  }
  event->setDropAction(Qt::CopyAction); event->accept();
  if (commit) {
    const auto result = tags ? editor.materials.relink(targets,id) : editor.materials.assign(targets,id);
    if (!result.ok) {event->ignore();failed(QString::fromStdString(result.message));}
    else changed();
  }
  return true;
}

std::optional<DraggedSwatch> dragged_swatch(const QMimeData* mime, const core::Document& document) {
  if (!mime || !mime->hasFormat(QString::fromLatin1(kSwatchMimeType))) return std::nullopt;
  const core::Uuid id{mime->data(QString::fromLatin1(kSwatchMimeType)).toStdString()};
  if (const auto* swatch = document.swatches.find_swatch(id)) return DraggedSwatch{id, swatch, &document};
  const auto& library_of = swatch_sampling_hooks().library_of_swatch;
  const auto* library = library_of ? library_of(id) : nullptr;
  const auto* swatch = library ? library->swatches.find_swatch(id) : nullptr;
  return swatch ? std::optional{DraggedSwatch{id, swatch, library}} : std::nullopt;
}

std::optional<core::Uuid> swatch_drag_id(const QMimeData* mime, const core::Document& document) {
  const auto dragged = dragged_swatch(mime, document);
  return dragged ? std::optional{dragged->id} : std::nullopt;
}

std::optional<core::Color> dragged_plain_color(const QMimeData* mime) {
  if (!mime || !mime->hasFormat(QString::fromLatin1(kSwatchColorMimeType))) return std::nullopt;
  return core::parse_color_hex(mime->data(QString::fromLatin1(kSwatchColorMimeType)).toStdString());
}

core::SwatchApplyMode swatch_apply_mode(Qt::KeyboardModifiers modifiers) noexcept {
  return modifiers.testFlag(Qt::AltModifier) ? core::SwatchApplyMode::link : core::SwatchApplyMode::copy;
}

std::size_t swatch_eligible_count(const core::Document& document, const core::SwatchIntent& swatch,
                                  const std::vector<core::AnimationPropertyAddress>& targets,
                                  core::SwatchApplyMode mode) {
  const bool link = mode == core::SwatchApplyMode::link ||
      (mode == core::SwatchApplyMode::automatic && swatch.type != core::SwatchType::plain);
  if (link && swatch.type == core::SwatchType::plain) return 0;
  if (swatch.kind == core::SwatchKind::gradient)  // SWATCH-002: Fill/Stroke gradient fields.
    return static_cast<std::size_t>(std::ranges::count_if(targets, [&](const auto& target) {
      const auto field = core::gradient_apply_field(document, target);
      return field && (!link || core::gradient_swatch_linkable(document, *field));
    }));
  return static_cast<std::size_t>(std::ranges::count_if(targets, [&](const auto& requested) {
    const auto target = core::canonical_color_address(document, requested);
    if (link) return core::swatch_link(document, target) != nullptr || core::swatch_linkable(document, target);
    return core::animatable_property_type(document, target.owner, target.property) == core::AnimationValueType::color &&
           (core::swatch_link(document, target) || core::animation_component_editable(document, target));
  }));
}

QString swatch_drop_tip(const core::Document& document, const core::SwatchIntent& swatch,
                        const std::vector<core::AnimationPropertyAddress>& targets, core::SwatchApplyMode mode) {
  const bool link = mode == core::SwatchApplyMode::link ||
      (mode == core::SwatchApplyMode::automatic && swatch.type != core::SwatchType::plain);
  const auto eligible = swatch_eligible_count(document, swatch, targets, mode);
  auto tip = QStringLiteral("%1 '%2' to %3 target%4").arg(link ? QStringLiteral("Link") : QStringLiteral("Copy"))
      .arg(swatch_display_name(swatch)).arg(eligible).arg(eligible == 1 ? QString{} : QStringLiteral("s"));
  if (eligible < targets.size()) tip += QStringLiteral(" · %1 ineligible skipped").arg(targets.size() - eligible);
  if (link && swatch.type == core::SwatchType::plain) tip = QStringLiteral("Plain swatches copy; convert to Global to link");
  return tip;
}

namespace {
// The tip follows the pointer and keeps clear of it. Qt leaves an unchanged tip where it
// first appeared, so a pointer moving right and down walks onto it, and the tip window then
// takes the drop. The one-pixel rect makes Qt move the tip on every drag move.
void show_drop_tip(QWidget& widget, QPointF position, const QString& text) {
  const auto point = position.toPoint() + QPoint(12, 12);
  QToolTip::showText(widget.mapToGlobal(point), text, &widget, QRect(point, QSize(1, 1)));
}

// Targets a copied color can write: linked ones lose their link first.
std::vector<core::AnimationPropertyAddress> plain_color_targets(
    const core::Document& document, const std::vector<core::AnimationPropertyAddress>& targets) {
  std::vector<core::AnimationPropertyAddress> eligible;
  for (const auto& requested : targets) {
    auto target = core::canonical_color_address(document, requested);
    if (core::animatable_property_type(document, target.owner, target.property) == core::AnimationValueType::color &&
        (core::swatch_link(document, target) || core::animation_component_editable(document, target)))
      eligible.push_back(std::move(target));
  }
  return eligible;
}

// A solid color replaces a gradient's look: Fills leave their gradient type and Strokes
// disable their along-path gradient, which stays authored intent.
core::ActionResult switch_targets_to_solid(core::EditorServices& editor,
                                           const std::vector<core::AnimationPropertyAddress>& targets) {
  std::vector<core::AppearanceEntrySelection> fills, strokes;
  for (const auto& address : targets)
    for (const auto kind : {core::AppearanceOwnerKind::base, core::AppearanceOwnerKind::style_definition}) {
      const core::AppearanceTarget target{kind, address.owner};
      const auto* entries = editor.session.document().appearance.appearance_entries(target);
      if (!entries) continue;
      for (const auto& entry : *entries) {
        if (core::appearance_color_animation_property(entry.id) != address.property) continue;
        if (entry.kind == core::AppearanceEntryKind::fill && entry.material.type != core::FillMaterialType::solid &&
            entry.material.type != core::FillMaterialType::unknown)
          fills.push_back({target, entry.id});
        else if (entry.kind == core::AppearanceEntryKind::stroke && entry.path_length_material &&
                 entry.path_length_material->enabled)
          strokes.push_back({target, entry.id});
      }
    }
  core::ActionResult result{true, {}};
  if (!fills.empty()) result = editor.appearance.set_fill_material_type(fills, core::FillMaterialType::solid);
  if (result.ok && !strokes.empty()) result = editor.appearance.set_path_length_material(strokes, false);
  return result;
}

core::ActionResult apply_plain_color(core::EditorServices& editor, core::Color color,
                                     const std::vector<core::AnimationPropertyAddress>& targets) {
  const auto& document = editor.session.document();
  const auto eligible = plain_color_targets(document, targets);
  std::vector<core::AnimationPropertyAddress> linked;
  std::vector<core::AnimationSample> values;
  for (const auto& target : eligible) {
    if (core::swatch_link(document, target)) linked.push_back(target);
    values.push_back({{}, target.owner, target.property, color});
  }
  // A copied color replaces links, so the edit never retargets their swatch.
  core::ActionResult result{true, {}};
  if (!linked.empty()) result = editor.swatches.make_swatch_links_unique(linked);
  return result.ok ? editor.colors.edit_color_values(values, "Apply Color") : result;
}

core::ActionResult apply_dropped_swatch(core::EditorServices& editor, const DraggedSwatch& dragged,
                                        const std::vector<core::AnimationPropertyAddress>& targets,
                                        core::SwatchApplyMode mode) {
  auto id = dragged.id;
  if (dragged.source != &editor.session.document()) {
    const auto& use = swatch_sampling_hooks().use_library_swatch;
    const auto used = use ? use(dragged.id) : std::nullopt;
    if (!used) return {false, "The library swatch could not be added to the document"};
    id = *used;
  }
  return editor.swatches.apply_swatch(id, targets, mode);
}
}  // namespace

bool handle_swatch_drop(core::EditorServices& editor, QDropEvent* event, QWidget* widget,
                        const std::vector<core::AnimationPropertyAddress>& targets, bool drop,
                        const std::function<void()>& changed, const std::function<void(QString)>& failed) {
  const auto& document = editor.session.document();
  const auto dragged = dragged_swatch(event->mimeData(), document);
  const auto color = dragged ? std::nullopt : dragged_plain_color(event->mimeData());
  if (!dragged && !color) return false;
  const auto mode = swatch_apply_mode(event->modifiers());
  const auto eligible = dragged ? swatch_eligible_count(document, *dragged->swatch, targets, mode)
                                : plain_color_targets(document, targets).size();
  const auto show_tip = [&] {
    if (!widget || targets.empty()) { QToolTip::hideText(); return; }
    show_drop_tip(*widget, event->position(),
        dragged ? swatch_drop_tip(document, *dragged->swatch, targets, mode)
                : QStringLiteral("Copy color to %1 target%2").arg(eligible).arg(eligible == 1 ? QString{} : QStringLiteral("s")));
  };
  if (targets.empty() || editor.session.transaction_active() || eligible == 0) {
    if (!drop) show_tip();
    if (event->type() == QEvent::DragEnter) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
    } else {
      event->ignore();
    }
    return true;
  }
  if (!drop) {
    show_tip();
    event->setDropAction(Qt::CopyAction);
    event->accept();
    return true;
  }
  QToolTip::hideText();
  const bool solid = !dragged || dragged->swatch->kind == core::SwatchKind::color;
  auto result = editor.session.begin_transaction(dragged ? "Apply Swatch" : "Apply Color");
  if (result.ok && solid) result = switch_targets_to_solid(editor, targets);
  if (result.ok) result = dragged ? apply_dropped_swatch(editor, *dragged, targets, mode)
                                  : apply_plain_color(editor, *color, targets);
  if (!result.ok) {
    (void)editor.session.cancel_transaction();
    event->ignore();
    if (failed) failed(QString::fromStdString(result.message));
    return true;
  }
  const auto skipped = result.message;
  result = editor.session.commit_transaction();
  if (!result.ok) {
    event->ignore();
    if (failed) failed(QString::fromStdString(result.message));
    return true;
  }
  event->setDropAction(Qt::CopyAction);
  event->accept();
  if (changed) changed();
  // Report skipped targets (the result message carries the count).
  if (!skipped.empty() && failed) failed(QString::fromStdString(skipped));
  return true;
}

std::optional<core::Color> accept_ramp_stop_drag(core::EditorServices& editor, QDropEvent* event, QWidget* widget,
                                                 bool drop, bool available, bool can_link) {
  const auto dragged = dragged_swatch(event->mimeData(), editor.session.document());
  const auto color = dragged
      ? core::sampled_swatch_color(*dragged->source, dragged->id, editor.timeline.current_frame())
      : dragged_plain_color(event->mimeData());
  if (!color) {
    event->ignore();
    return std::nullopt;
  }
  const auto mode = swatch_apply_mode(event->modifiers());
  const bool link = can_link && dragged && mode == core::SwatchApplyMode::link;
  const bool plain_link = link && dragged->swatch->type == core::SwatchType::plain;
  if (plain_link && !drop && widget) {
    show_drop_tip(*widget, event->position(), swatch_drop_tip(editor.session.document(), *dragged->swatch, {}, mode));
  }
  if (!available || editor.session.transaction_active() || plain_link) {
    // Keep the drag alive on entry: it may still reach a stop, see handle_swatch_drop.
    if (event->type() == QEvent::DragEnter) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
    } else {
      event->ignore();
    }
    return std::nullopt;
  }
  event->setDropAction(Qt::CopyAction);
  event->accept();
  if (drop) {
    QToolTip::hideText();
    return color;
  }
  if (widget) {
    show_drop_tip(*widget, event->position(),
        dragged ? (link ? QStringLiteral("Add a key linked to '%1'") : QStringLiteral("Add a key with '%1'"))
                      .arg(QString::fromStdString(dragged->swatch->name))
                : QStringLiteral("Add a key with this color"));
  }
  return std::nullopt;
}

core::ActionResult apply_dragged_swatch(core::EditorServices& editor, const QDropEvent& event,
                                        const std::vector<core::AnimationPropertyAddress>& stops) {
  const auto dragged = dragged_swatch(event.mimeData(), editor.session.document());
  if (!dragged) return {true, {}};
  return apply_dropped_swatch(editor, *dragged, stops, swatch_apply_mode(event.modifiers()));
}

std::vector<core::AnimationPropertyAddress> swatch_object_targets(
    const core::EditorServices& editor, const core::Uuid& object, core::AppearanceEntryKind kind,
    std::optional<core::AnimationPropertyAddress> field) {
  const auto& selection = editor.session.selection().ordered;
  std::vector<core::Uuid> objects{object};
  if (std::ranges::find(selection, object) != selection.end()) objects = selection;
  std::vector<core::AnimationPropertyAddress> targets;
  if (field) targets.push_back(*field);
  for (const auto& id : objects) {
    const auto* appearance = editor.session.document().appearance.appearance_of(id);
    if (!appearance) continue;
    const auto entry = std::ranges::find(appearance->base_entries, kind, &core::AppearanceEntry::kind);
    if (entry == appearance->base_entries.end()) continue;
    core::AnimationPropertyAddress address{appearance->owner, core::appearance_color_animation_property(entry->id)};
    if (field && id == object) continue;  // The field under the pointer stands for its object.
    if (std::ranges::find(targets, address) == targets.end()) targets.push_back(std::move(address));
  }
  return targets;
}

std::optional<core::Color> dragged_color(const QMimeData* mime, const core::Document& document) {
  if (!mime) return std::nullopt;
  if (mime->hasFormat(QString::fromLatin1(kSwatchColorMimeType)))
    return core::parse_color_hex(mime->data(QString::fromLatin1(kSwatchColorMimeType)).toStdString());
  if (const auto* entry = resolve_appearance_drag(mime, document)) return entry->color;
  return std::nullopt;
}

SwatchSamplingHooks& swatch_sampling_hooks() {
  static SwatchSamplingHooks hooks;
  return hooks;
}

namespace {
// The control's configured chain badge: a direct child (color cards) or a
// sibling (Fill/Stroke samplers inside their quick or compact control).
SwatchLinkBadge* control_badge(QWidget& owner) {
  for (QObject* scope : {static_cast<QObject*>(&owner), static_cast<QObject*>(owner.parentWidget())}) {
    if (!scope) continue;
    for (auto* child : scope->children())
      if (auto* badge = dynamic_cast<SwatchLinkBadge*>(child); badge && badge->configured()) return badge;
  }
  return nullptr;
}

// The cancelled sample must not leave its preview transaction open: the link or
// new swatch is its own undo record.
SwatchLinkBadge* sample_badge(QWidget& owner) {
  auto* badge = control_badge(owner);
  if (badge && badge->editor()->session.transaction_active()) (void)badge->editor()->session.cancel_transaction();
  return badge;
}

// Sampling keeps its own keys, unlike a swatch drop: Ctrl+Alt links, Alt copies, and
// otherwise Global links and Plain copies.
bool sampling_link_modifiers(Qt::KeyboardModifiers modifiers) noexcept {
  return modifiers.testFlag(Qt::AltModifier) &&
         (modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::MetaModifier));
}

core::SwatchApplyMode sampling_apply_mode(Qt::KeyboardModifiers modifiers) noexcept {
  if (sampling_link_modifiers(modifiers)) return core::SwatchApplyMode::link;
  return modifiers.testFlag(Qt::AltModifier) ? core::SwatchApplyMode::copy : core::SwatchApplyMode::automatic;
}
}  // namespace

std::optional<ColorLinkSample> sampled_color_link(QWidget& owner, QPoint global, Qt::KeyboardModifiers modifiers) {
  auto& hooks = swatch_sampling_hooks();
  if (!sampling_link_modifiers(modifiers) || !hooks.color_link_at || !control_badge(owner)) return std::nullopt;
  return hooks.color_link_at(global);
}

bool link_sampled_color(QWidget& owner, const core::AnimationPropertyAddress& source) {
  auto* badge = sample_badge(owner);
  return badge && badge->linkWithColor(source);
}

void warn_sampled_link(QWidget& owner, const QString& message) {
  if (message.isEmpty()) return;
  if (auto* badge = control_badge(owner)) badge->reportFailure(message);
}

std::optional<SwatchChip> track_palette_sample(QWidget& owner, QPoint global) {
  const auto& hooks = swatch_sampling_hooks();
  if (!hooks.palette_track || !control_badge(owner)) return std::nullopt;
  return hooks.palette_track(global);
}

void end_palette_sample() {
  if (const auto& hooks = swatch_sampling_hooks(); hooks.palette_end) hooks.palette_end();
}

bool palette_chip_links(const SwatchChip& chip, Qt::KeyboardModifiers modifiers) noexcept {
  if (chip.source != SwatchChip::Source::swatch) return false;
  const auto mode = sampling_apply_mode(modifiers);
  return mode == core::SwatchApplyMode::link ||
         (mode == core::SwatchApplyMode::automatic && chip.type != core::SwatchType::plain);
}

bool apply_palette_swatch(QWidget& owner, const SwatchChip& chip, Qt::KeyboardModifiers modifiers) {
  auto* badge = sample_badge(owner);
  return badge && badge->apply(chip.id, sampling_apply_mode(modifiers));
}

bool swatches_panel_drop_at(QWidget& owner, QPoint global) {
  const auto& hooks = swatch_sampling_hooks();
  return hooks.swatches_panel_at && control_badge(owner) && hooks.swatches_panel_at(global);
}

bool create_swatch_from_control(QWidget& owner) {
  auto* badge = sample_badge(owner);
  return badge && badge->createSwatch();
}

const QCursor& swatch_link_cursor() {
  static const QCursor cursor = [] {
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& [color, width] : {std::pair{QColor(0, 0, 0, 200), 3.0}, std::pair{QColor(Qt::white), 1.0}}) {
      painter.setPen(QPen(color, width));
      painter.drawLine(QPointF(10, 2), QPointF(10, 18));
      painter.drawLine(QPointF(2, 10), QPointF(18, 10));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#242424")));
    painter.drawRoundedRect(QRectF(15, 15, 16, 16), 4, 4);
    painter.drawPixmap(16, 16, ui_icon(u"link", {14, 14}, "#D6924E").pixmap(14, 14));
    return QCursor(pixmap, 10, 10);
  }();
  return cursor;
}

}  // namespace vecto::ui::windows
