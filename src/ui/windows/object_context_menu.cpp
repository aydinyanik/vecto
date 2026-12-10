#include "vecto/core/motion_tracking.hpp"
#include "object_context_menu.hpp"
#include "animation_clip_apply.hpp"
#include "attribute_help.hpp"
#include "mask_source_sampler.hpp"
#include "scene_placement_menu.hpp"
#include "tracking_pin_surface.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/solid_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/mask_object.hpp"

#include <algorithm>
#include <stdexcept>
#include "vecto/core/image_intent.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/document_properties.hpp"
#include <cmath>
#include "vecto/core/image_commands.hpp"
#include "attribute_tooltips.hpp"
#include "asset_drag_drop.hpp"
#include "product_dialog.hpp"
#include "vecto/core/document_codec.hpp"
#include <QtCore/QUuid>

namespace vecto::ui::windows {

namespace {
constexpr qsizetype clipboard_limit = 128 * 1024 * 1024;
const QByteArray clipboard_header = QByteArrayLiteral("VECTO-OBJECTS-1\n");
constexpr auto clipboard_origin_mime = "application/x-vecto-object-origin";
QString clipboard_owner_token() {
  constexpr auto key = "vectoObjectClipboardOwner";
  auto token = qApp->property(key).toString();
  if (token.isEmpty()) {
    token = QUuid::createUuid().toString();
    qApp->setProperty(key, token);
  }
  return token;
}
QByteArray object_clipboard_data() {
  const auto* mime = QApplication::clipboard()->mimeData();
  if (!mime) return {};
  auto data = mime->data(QString::fromLatin1(kVectoObjectClipboardMime));
  if (data.size() > clipboard_limit || !data.startsWith(clipboard_header)) return {};
  return data;
}
std::vector<core::Uuid> object_clipboard_ids(const QByteArray& data) {
  const auto end = data.indexOf("\n\n", clipboard_header.size());
  if (end < 0 || end > 4 * 1024 * 1024) return {};
  std::vector<core::Uuid> ids;
  const auto lines = data.mid(clipboard_header.size(), end - clipboard_header.size()).split('\n');
  for (const QByteArray& line : lines) {
    if (!line.isEmpty()) ids.push_back(core::Uuid{line.toStdString()});
  }
  return ids;
}
}  // namespace

bool clipboard_has_image() {
  const auto* mime = QApplication::clipboard()->mimeData();
  return mime && (mime->hasImage() || mime->hasFormat(QStringLiteral("image/png")));
}

std::vector<core::Uuid> copied_object_ids() {
  return object_clipboard_ids(object_clipboard_data());
}

namespace {
constexpr auto pixels_clipboard_mime = "application/x-vecto-copied-pixels";
QByteArray& pixels_clipboard_mark() {
  static QByteArray mark;
  return mark;
}
}  // namespace

void mark_clipboard_pixels() {
  static unsigned copies = 0;
  // This process and this copy: another Vecto's copied pixels are not ours.
  pixels_clipboard_mark() = (clipboard_owner_token() + QStringLiteral("/%1").arg(++copies)).toUtf8();
  auto* mime = new QMimeData;
  mime->setData(QString::fromLatin1(pixels_clipboard_mime), pixels_clipboard_mark());
  QApplication::clipboard()->setMimeData(mime);
}

bool clipboard_holds_pixels() {
  const auto* mime = QApplication::clipboard()->mimeData();
  return mime && !pixels_clipboard_mark().isEmpty() &&
         mime->data(QString::fromLatin1(pixels_clipboard_mime)) == pixels_clipboard_mark() &&
         core::PaintLayerCommands::has_copied_pixels();
}

bool copy_selected_objects(const core::EditorServices& editor) {
  const auto roots = editor.session.document().hierarchy_roots(editor.session.selection().ordered);
  if (roots.empty()) return false;
  QByteArray encoded = clipboard_header;
  QStringList labels;
  for (const auto& id : roots) {
    encoded += QByteArray::fromStdString(id.text());
    encoded += '\n';
    labels.push_back(QString::fromStdString(std::string(editor.session.document().name_of(id))));
  }
  try {
    if (encoded.size() > 4 * 1024 * 1024 ||
        core::DocumentCodec::encoded_size(editor.session.document(), clipboard_limit) >=
        static_cast<std::size_t>(clipboard_limit - encoded.size() - 1))
      throw std::runtime_error("The document is too large for the object clipboard (128 MiB limit)");
    encoded += '\n';
    encoded += QByteArray::fromStdString(core::DocumentCodec::encode(editor.session.document()));
  } catch (const std::exception& error) {
    show_message(QApplication::activeWindow(), DialogTone::warning, QStringLiteral("Copy objects"),
                 QString::fromUtf8(error.what()));
    return false;
  }
  auto* mime = new QMimeData;
  mime->setData(QString::fromLatin1(kVectoObjectClipboardMime), encoded);
  mime->setData(QString::fromLatin1(clipboard_origin_mime), clipboard_owner_token().toUtf8());
  mime->setText(labels.join(QStringLiteral("\n")));
  QApplication::clipboard()->setMimeData(mime);
  return true;
}

core::ActionResult paste_copied_objects(core::EditorServices& editor) {
  const auto data = object_clipboard_data();
  const auto ids = object_clipboard_ids(data);
  if (ids.empty()) return {false, "The clipboard does not contain Vecto objects"};
  const auto start = data.indexOf("\n\n", clipboard_header.size()) + 2;
  core::Document source(false);
  const auto decoded = core::DocumentCodec::decode(
      std::string_view(data.constData() + start, static_cast<std::size_t>(data.size() - start)), source);
  if (!decoded.ok) return decoded;
  if (std::ranges::any_of(ids, [&](const core::Uuid& id) { return !source.contains_node(id); }))
    return {false, "The clipboard contains an invalid object selection"};
  // Retain linked-duplicate semantics within the same document. Across projects,
  // use the captured authored snapshot, independent of the source window's lifetime.
  const auto* mime = QApplication::clipboard()->mimeData();
  const bool local_copy = mime && mime->data(QString::fromLatin1(clipboard_origin_mime)) == clipboard_owner_token().toUtf8();
  if (local_copy && source.id() == editor.session.document().id() &&
      std::ranges::all_of(ids, [&](const core::Uuid& id) { return editor.session.document().contains_node(id); }))
    return editor.hierarchy.paste_hierarchy(ids);
  return editor.hierarchy.paste_hierarchy(source, ids);
}

namespace {
core::BranchRasterizer& branch_rasterizer() {
  static core::BranchRasterizer rasterizer;
  return rasterizer;
}
}  // namespace

void set_branch_rasterizer(core::BranchRasterizer rasterizer) { branch_rasterizer() = std::move(rasterizer); }
bool branch_rasterizer_available() noexcept { return static_cast<bool>(branch_rasterizer()); }
core::BranchRasterizer installed_branch_rasterizer() { return branch_rasterizer(); }

core::ActionResult rasterize_selection(core::EditorServices& editor, bool keep_source) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto result = editor.paint_layers.rasterize_selection(branch_rasterizer(), keep_source);
  QApplication::restoreOverrideCursor();
  return result;
}

core::ActionResult rasterize_images(core::EditorServices& editor) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto result = editor.paint_layers.rasterize_images(branch_rasterizer());
  QApplication::restoreOverrideCursor();
  return result;
}

core::TrimReport trim_objects(core::EditorServices& editor, const std::vector<core::Uuid>& targets, core::TrimBounds bounds) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto report = editor.paint_layers.trim_to_bounds(branch_rasterizer(), targets, bounds);
  QApplication::restoreOverrideCursor();
  return report;
}

bool can_trim(const core::EditorServices& editor, bool all) {
  if (!branch_rasterizer_available() || editor.session.text_edit()) return false;
  const auto& document = editor.session.document();
  if (all) return !core::trim_targets(document).empty();
  return std::ranges::any_of(editor.session.selection().ordered,
                             [&](const core::Uuid& id) { return core::trim_applies(document, id); });
}

bool selection_can_apply_scale(const core::EditorServices& editor) {
  if (!branch_rasterizer_available() || editor.session.text_edit()) return false;
  const auto& document = editor.session.document();
  const auto& shown = editor.session.displayed_document();
  return std::ranges::any_of(editor.session.selection().ordered, [&](const core::Uuid& id) {
    const auto* image = document.raster.find_image(id);
    const bool still = image ? !image->video && !image->gltf && !core::is_editorial_audio(*image)
                             : document.raster.find_paint_layer(id) != nullptr;
    if (!still) return false;
    const auto* transform = shown.transform_of(id);
    const bool scaled = transform && (transform->affine || std::abs(transform->scale.x - 1) > 1e-9 ||
                                      std::abs(transform->scale.y - 1) > 1e-9);
    return scaled || std::ranges::any_of(document.composed_read_animation_tracks(), [&](const core::AnimationTrack& track) {
      return track.owner == id && (track.property == core::kTransformScaleX || track.property == core::kTransformScaleY);
    });
  });
}

core::ActionResult apply_scale(core::EditorServices& editor) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto result = editor.paint_layers.apply_scale(branch_rasterizer());
  QApplication::restoreOverrideCursor();
  return result;
}

core::ActionResult load_pixel_selection(core::EditorServices& editor, const core::Uuid& source,
                                        core::PixelSelectionCombine combine, bool invert) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto result = editor.paint_layers.load_pixel_selection(source, combine, invert, branch_rasterizer());
  QApplication::restoreOverrideCursor();
  return result;
}

core::ActionResult sample_visible_pixels(core::EditorServices& editor, const core::Uuid& layer, core::PixelRect rect,
                                         core::ContentFillImage& out) {
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto result = editor.paint_layers.sample_visible_pixels(layer, rect, branch_rasterizer(), out);
  QApplication::restoreOverrideCursor();
  return result;
}

bool selection_convertible_to_curves(const core::EditorServices& editor) {
  return std::ranges::any_of(editor.session.selection().ordered, [&](const auto& id) {
    return editor.session.document().find_primitive(id);
  });
}

bool selection_has_text(const core::EditorServices& editor) {
  return std::ranges::any_of(editor.session.selection().ordered, [&](const auto& id) {
    return editor.session.document().find_text(id) != nullptr;
  });
}

bool selection_can_merge_curves(const core::EditorServices& editor) {
  const auto selected = selected_visual_objects(editor);
  // Paint Layers are pixels; they have no curves to merge.
  const auto& document = editor.session.document();
  if (std::ranges::any_of(editor.session.selection().ordered,
                          [&](const auto& id) { return document.raster.find_paint_layer(id) != nullptr; }))
    return false;
  return !editor.session.text_edit() && (selected.size() >= 2 ||
      (selected.size() == 1 && !editor.session.document().find_path(selected.front())));
}

void insert_convert_to_curves(QMenu& convert_menu, const QString& object_name, std::function<void()> convert) {
  auto* action = new QAction(QStringLiteral("Convert to Curves"), &convert_menu);
  action->setObjectName(object_name);
  convert_menu.insertAction(convert_menu.actions().value(0), action);
  QObject::connect(action, &QAction::triggered, &convert_menu, std::move(convert));
}

void add_convert_to_curves(QMenu& menu, const QString& object_name, std::function<void()> convert) {
  if (auto* submenu = menu.findChild<QMenu*>(QStringLiteral("ConvertObjectMenu"), Qt::FindDirectChildrenOnly))
    insert_convert_to_curves(*submenu, object_name, std::move(convert));
}

void add_mask_action(QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
                     std::function<void(QString)> failed, bool focused_effect) {
  auto* action = menu.addAction(ui_icon(u"mask-plus", {16, 16}), QStringLiteral("Add Mask"));
  action->setObjectName("ObjectManagerAddMask");
  action->setToolTip(attribute_tooltip("ObjectManagerAddMask"));
  menu.setToolTipsVisible(true);
  const auto effect = focused_effect ? editor.session.selected_effect() : std::nullopt;
  action->setEnabled(std::ranges::any_of(editor.session.selection().ordered, [&](const auto& owner) {
    return editor.masks.can_add(owner, effect ? std::optional{effect->effect} : std::nullopt);
  }));
  QObject::connect(action, &QAction::triggered, &menu, [&editor, changed, failed, focused_effect, parent = menu.parentWidget()] {
    const auto result = editor.masks.add_to_selection(focused_effect);
    if (!result.ok) { failed(QString::fromStdString(result.message)); return; }
    changed();
    if (parent) start_mask_source_sampler(editor, parent, changed, failed);
  });
}

bool selection_can_create_mask(const core::EditorServices& editor) {
  return std::ranges::any_of(selected_visual_objects(editor), [&](const core::Uuid& id) {
    return !editor.session.document().masks.find(id) && !editor.session.document().find_effector(id);
  });
}

std::vector<core::Uuid> selected_visual_objects(const core::EditorServices& editor) {
  auto result = editor.session.selection().ordered;
  std::erase_if(result, [&](const auto& id) {
    const auto* image = editor.session.document().raster.find_image(id);
    return image && core::is_editorial_audio(*image);
  });
  return result;
}

void add_selection_object_creation(QMenu& menu, core::EditorServices& editor,
    std::function<void()> changed, std::function<void(QString)> failed) {
  auto* action = menu.addAction(QStringLiteral("Create Selection Object from Selection"));
  action->setObjectName(QStringLiteral("CreateSelectionObjectFromSelection"));
  action->setToolTip(attribute_tooltip(action->objectName()));
  menu.setToolTipsVisible(true);
  const auto refresh = [&editor, action] { action->setEnabled(!editor.session.selection().ordered.empty()); };
  refresh();
  QObject::connect(&menu, &QMenu::aboutToShow, action, refresh);
  QObject::connect(action, &QAction::triggered, action, [&editor, changed, failed] {
    const auto result = editor.creation.create_selection_object_from_selection();
    if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
  });
}

void populate_convert_menu(QMenu& convert, core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* dialog_parent) {
  convert.setToolTipsVisible(true);
  if (!editor.session.selection().ordered.empty()) {
    add_selection_object_creation(convert, editor, changed, failed);
    convert.addSeparator();
  }
  const bool releasable = editor.hierarchy.selection_has_releasable_modifiers();
  const auto add_release = [&](QMenu& target, const QString& label, bool preserve) {
    auto* action = target.addAction(label);
    action->setEnabled(releasable);
    QObject::connect(action, &QAction::triggered, action,
        [&editor, changed, failed, preserve] {
          const auto result = editor.hierarchy.release_selected_modifiers(preserve);
          if (!result.ok) failed(QString::fromStdString(result.message));
          else changed();
        });
  };
  if (releasable && editor.hierarchy.selection_release_has_animation()) {
    auto* release = convert.addMenu(QStringLiteral("Release"));
    add_release(*release, QStringLiteral("Preserve Animation"), true);
    add_release(*release, QStringLiteral("Drop Animation"), false);
  } else {
    add_release(convert, QStringLiteral("Release"), true);
  }
  const bool knife = std::ranges::any_of(editor.session.selection().ordered,
      [&](const auto& id) {
        const auto* generator = editor.session.document().find_generate_modifier(id);
        return core::is_knife(editor.session.document(), id) || editor.session.document().find_text(id) ||
            (generator && generator->kind == core::GenerateModifierKind::image_trace);
      });
  auto* collapse = convert.addAction(knife ? QStringLiteral("Convert to Curves") : QStringLiteral("Collapse"));
  collapse->setObjectName(QStringLiteral("CollapseToCurvesObjectAction"));
  collapse->setToolTip(QStringLiteral("Collapse the evaluated result at the current frame into editable curves or a point cloud"));
  collapse->setEnabled(editor.hierarchy.selection_can_collapse());
  QObject::connect(collapse, &QAction::triggered, collapse,
      [&editor, changed, failed] {
        const auto result = editor.hierarchy.collapse_selection();
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });
  if (selection_has_text(editor)) {
    auto* glyphs = convert.addAction(QStringLiteral("Convert Glyphs to Curves"));
    glyphs->setObjectName(QStringLiteral("ConvertGlyphsToCurvesObjectAction"));
    glyphs->setToolTip(QStringLiteral("Replace text with one editable curve per glyph, each pivoting on the baseline"));
    glyphs->setEnabled(editor.hierarchy.selection_can_collapse());
    QObject::connect(glyphs, &QAction::triggered, glyphs, [&editor, changed, failed] {
      const auto result = editor.paths.convert_selection_glyphs_to_curves();
      if (!result.ok) failed(QString::fromStdString(result.message));
      else changed();
    });
  }
  auto* merge = convert.addAction(QStringLiteral("Merge Curves"));
  merge->setObjectName(QStringLiteral("MergeCurvesObjectAction"));
  merge->setToolTip(QStringLiteral("Convert the selection to curves and join them into one curve that uses the last-selected object's fill and stroke"));
  merge->setEnabled(selection_can_merge_curves(editor));
  QObject::connect(merge, &QAction::triggered, merge, [&editor, changed, failed] {
    const auto result = editor.paths.merge_selected_curves();
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
  auto* merge_layers = convert.addAction(QStringLiteral("Merge Paint Layers"));
  merge_layers->setObjectName(QStringLiteral("MergePaintLayersObjectAction"));
  merge_layers->setToolTip(attribute_tooltip(QStringLiteral("convert.merge_paint_layers")));
  merge_layers->setEnabled(branch_rasterizer_available() && !editor.paint_layers.mergeable_paint_layers().empty());
  QObject::connect(merge_layers, &QAction::triggered, merge_layers, [&editor, changed, failed] {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = editor.paint_layers.merge_paint_layers(branch_rasterizer());
    QApplication::restoreOverrideCursor();
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
  auto* split = convert.addAction(QStringLiteral("Split by Connectivity"));
  split->setObjectName(QStringLiteral("SplitCurvesObjectAction"));
  split->setToolTip(QStringLiteral("Split each selected curve into one curve per unconnected part; holes stay with the shape they cut"));
  split->setEnabled(!editor.session.text_edit() && std::ranges::any_of(editor.session.selection().ordered, [&](const auto& id) {
    const auto* path = editor.session.document().find_path(id);
    return path && path->contours.size() >= 2;
  }));
  QObject::connect(split, &QAction::triggered, split, [&editor, changed, failed] {
    const auto result = editor.paths.split_selected_curves();
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
  // Explicit entries: an open menu closes on Alt, so a held modifier cannot pick the copy.
  const auto add_rasterize = [&](QString label, QString object_name, QString tooltip, bool keep_source) {
    auto* action = convert.addAction(label);
    action->setObjectName(object_name);
    action->setToolTip(tooltip);
    action->setEnabled(branch_rasterizer_available() && !selected_visual_objects(editor).empty());
    QObject::connect(action, &QAction::triggered, action, [&editor, changed, failed, keep_source] {
      const auto result = rasterize_selection(editor, keep_source);
      if (!result.ok) failed(QString::fromStdString(result.message));
      else changed();
    });
  };
  add_rasterize(QStringLiteral("Rasterize"), QStringLiteral("RasterizeObjectAction"),
      QStringLiteral("Replace the selection with Paint Layers of its current frame, effects baked"), false);
  add_rasterize(QStringLiteral("Rasterize Copy"), QStringLiteral("RasterizeCopyObjectAction"),
      QStringLiteral("Add Paint Layers of the selection's current frame, effects baked, above the intact sources"), true);
  auto* apply = convert.addAction(QStringLiteral("Apply Scale"));
  apply->setObjectName(QStringLiteral("ApplyScaleObjectAction"));
  apply->setToolTip(attribute_tooltip(QStringLiteral("canvas.selection.apply_scale")));
  apply->setEnabled(selection_can_apply_scale(editor));
  QObject::connect(apply, &QAction::triggered, apply, [&editor, changed, failed] {
    const auto result = apply_scale(editor);
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
  auto* make_3d = convert.addAction(QStringLiteral("Make 3D"));
  make_3d->setObjectName(QStringLiteral("Make3DObjectAction"));
  make_3d->setToolTip(QStringLiteral("Turn the selected filled shapes into 3D solids for the path tracer"));
  make_3d->setEnabled(editor.solids.can_make_3d());
  QObject::connect(make_3d, &QAction::triggered, make_3d, [&editor, changed, failed] {
    const auto result = editor.solids.make_3d();
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
  auto* remove_3d = convert.addAction(QStringLiteral("Remove 3D"));
  remove_3d->setObjectName(QStringLiteral("Remove3DObjectAction"));
  remove_3d->setToolTip(QStringLiteral("Remove the 3D solid from the selected objects. Their 2D artwork and 3D placement stay."));
  remove_3d->setVisible(editor.solids.can_remove_3d());
  QObject::connect(remove_3d, &QAction::triggered, remove_3d, [&editor, changed, failed] {
    const auto result = editor.solids.remove_3d();
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
  auto* extract = convert.addAction(QStringLiteral("Create Artboard from Selection…"));
  extract->setObjectName(QStringLiteral("CreateArtboardFromSelection"));
  extract->setEnabled(!editor.session.selection().ordered.empty());
  QObject::connect(extract, &QAction::triggered, extract, [&editor, dialog_parent, changed, failed] {
    extract_artboard_dialog(editor, dialog_parent, changed, failed);
  });
}

// Create Clip packages every key of the selection on the key target (on a layer, what the layer
// holds) and, on Base, its Drawing Layer exposures, with everything inside it, into one clip. The
// tooltip says what goes in and what stays as keys.
static void add_create_clip_action(QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
                                   std::function<void(QString)> failed) {
  auto* action = menu.addAction(QStringLiteral("Create Clip"));
  action->setObjectName(QStringLiteral("animation.clip.create"));
  const auto selected = editor.session.selection().ordered;
  const auto capture = core::animation_clip_capture(editor.session.document(), selected);
  action->setEnabled(capture.refusal.empty());
  QString detail;
  if (!capture.refusal.empty()) {
    detail = QString::fromStdString(capture.refusal);
  } else {
    std::vector<core::Uuid> owners;
    for (const auto* track : capture.tracks)
      if (std::ranges::find(owners, track->owner) == owners.end()) owners.push_back(track->owner);
    detail = QStringLiteral("Includes %1 keyed channels on %2 objects.").arg(capture.tracks.size()).arg(owners.size());
    if (capture.sheets.size() == 1)
      detail += QStringLiteral(" Includes the drawing exposures of 1 Drawing Layer.");
    else if (!capture.sheets.empty())
      detail += QStringLiteral(" Includes the drawing exposures of %1 Drawing Layers.").arg(capture.sheets.size());
    if (!capture.left_behind.empty()) {
      QStringList kept;
      for (const auto& entry : capture.left_behind) kept << QString::fromStdString(entry);
      detail += QStringLiteral(" Stays as keys: ") + kept.join(QStringLiteral(", ")) + QLatin1Char('.');
    }
  }
  // Rich text is what makes a Qt tooltip wrap.
  action->setToolTip(QStringLiteral("<qt>%1<br><br>%2</qt>")
                         .arg(attribute_tooltip(action->objectName()).toHtmlEscaped(), detail.toHtmlEscaped()));
  QObject::connect(action, &QAction::triggered, action, [&editor, changed, failed, selected] {
    const auto result = editor.timeline.create_animation_clip(selected);
    if (!result.ok) failed(QString::fromStdString(result.message));
    else changed();
  });
}

// Define Character (retargeting R1, plan section 10.6 item 1): the selected object becomes a
// character root; Suggest Chains runs at once and waits in Attributes for Accept.
static void add_define_character_action(QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
                                        std::function<void(QString)> failed) {
  auto* action = menu.addAction(QStringLiteral("Define Character"));
  action->setObjectName(QStringLiteral("character.define"));
  const auto& document = editor.session.document();
  const auto roots = document.hierarchy_roots(editor.session.selection().ordered);
  QString detail;
  if (roots.size() != 1 || !document.find_group(roots.front()))
    detail = QStringLiteral("Select one Group or Bone: the character's root.");
  else if (document.characters.find(roots.front()))
    detail = QStringLiteral("Already defined. Edit it in Attributes › Character › Character.");
  else if (document.characters.containing(roots.front()))
    detail = QStringLiteral("This object is a part of a defined character.");
  action->setEnabled(detail.isEmpty());
  if (detail.isEmpty())
    detail = QStringLiteral("Makes %1 a character with no chains yet. Fill them in at Attributes › Character › Character: "
                            "Suggest Chains, or Add Chain and click its parts on the canvas.")
                 .arg(QString::fromUtf8(document.name_of(roots.front()).data(), qsizetype(document.name_of(roots.front()).size())));
  action->setToolTip(QStringLiteral("<qt>%1<br><br>%2</qt>")
                         .arg(attribute_tooltip(action->objectName()).toHtmlEscaped(), detail.toHtmlEscaped()));
  if (!action->isEnabled()) return;
  QObject::connect(action, &QAction::triggered, action, [&editor, changed, failed, owner = roots.front()] {
    const auto result = editor.drawing_layers.define_character(owner);
    if (!result.ok) {
      failed(QString::fromStdString(result.message));
      return;
    }
    changed();
  });
}

// Animation groups the clip and character commands. It stays enabled while any of them is, so
// the disabled ones still explain themselves on hover.
static void add_animation_menu(QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
                               std::function<void(QString)> failed) {
  auto* animation = menu.addMenu(QStringLiteral("Animation"));
  animation->setObjectName(QStringLiteral("animation.clip.menu"));
  animation->setToolTipsVisible(true);
  animation->menuAction()->setToolTip(attribute_tooltip(animation->objectName()));
  add_create_clip_action(*animation, editor, changed, failed);
  add_apply_clip_menu(*animation, editor, changed, failed);
  animation->addSeparator();
  add_define_character_action(*animation, editor, changed, failed);
  const auto actions = animation->actions();
  const bool any_enabled = std::ranges::any_of(actions, [](const QAction* action) {
    return !action->isSeparator() && action->isEnabled();
  });
  animation->menuAction()->setEnabled(any_enabled);
}

void populate_default_object_menu(
    QMenu& menu, core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QMenu* physics_menu,
    std::function<void(const core::Uuid&)> frame_source, std::function<void()> paste_image, QMenu* constraints_menu) {
  menu.setToolTipsVisible(true);  // Only actions with an explicit tooltip show one.
  if (const auto selected = editor.session.selection().primary) {
    const auto* tracker = editor.session.document().motion_tracking.find(*selected);
    const auto footage = tracker ? editor.session.document().motion_tracking.footage(tracker->owner) : *selected;
    if (const auto* image = editor.session.document().raster.find_image(footage); image && image->video && !core::is_editorial_audio(*image)) {
      auto* track = menu.addAction(QStringLiteral("Track Motion")); track->setObjectName("tracking.context");
      track->setEnabled(editor.tracking.available());
      track->setToolTip(editor.tracking.available() ? attribute_tooltip("tracking.context") :
          QString::fromStdString(editor.tracking.unavailable_reason()));
      QObject::connect(track, &QAction::triggered, track, [&editor, changed, failed, footage] {
        const auto result = editor.tracking.create(footage, asset_creation_mode(QApplication::keyboardModifiers()));
        if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
      });
      // A tracker's selected tracks drive new Nulls under it (Track constraints).
      if (tracker) {
        const auto owner = tracker->owner;
        const bool tracks = !editor.tracking.selected_tracks(owner).empty();
        auto* nulls = menu.addAction(QStringLiteral("Create Null")); nulls->setObjectName("tracking.context.create-null");
        nulls->setEnabled(tracks);
        nulls->setToolTip(tracks ? attribute_tooltip("tracking.context.create-null") : QStringLiteral("Select one or more tracks first"));
        QObject::connect(nulls, &QAction::triggered, nulls, [&editor, changed, failed, owner] {
          const auto result = editor.tracking.create_nulls(owner);
          if (!result.ok) failed(QString::fromStdString(result.message)); else { editor.tracking.status(result.message); changed(); }
        });
        auto* steady = menu.addAction(QStringLiteral("Stabilize")); steady->setObjectName("tracking.context.stabilize");
        steady->setEnabled(tracks);
        steady->setToolTip(attribute_tooltip(tracks ? "tracking.context.stabilize" : "tracking.stabilize.no-selection"));
        QObject::connect(steady, &QAction::triggered, steady, [&editor, changed, failed, owner] {
          const auto result = editor.tracking.stabilize(owner);
          if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
        });
      }
    }
  }
  // Pin to Surface: the selected artwork follows a surface track through a Corner Pin.
  add_pin_to_surface_actions(menu, editor, menu.parentWidget() ? menu.parentWidget() : QApplication::activeWindow(), changed, failed);
  // Placement in a solved camera's scene (TRACK-003 T3b): Place at Scene Origin, on a landmark, on the ground.
  add_scene_placement_actions(menu, editor, changed, failed);
  // Release, Collapse and Rasterize replace the selection's procedural or vector
  // output; they share one submenu to keep the object menu short.
  auto* convert = menu.addMenu(QStringLiteral("Convert"));
  convert->setObjectName(QStringLiteral("ConvertObjectMenu"));
  populate_convert_menu(*convert, editor, changed, failed, menu.parentWidget());
  const bool visual = !selected_visual_objects(editor).empty();
  convert->setEnabled(visual);
  const bool selected = !editor.session.selection().ordered.empty();
  auto* clipboard = menu.addMenu(ui_icon(u"copy", {16, 16}), QStringLiteral("Copy && Duplicate"));
  clipboard->setObjectName(QStringLiteral("CopyDuplicateObjectMenu"));
  clipboard->setToolTipsVisible(true);
  auto* copy = clipboard->addAction(ui_icon(u"copy", {16, 16}), QStringLiteral("Copy"));
  copy->setToolTip(attribute_tooltip(QStringLiteral("CopyObjectsMenuAction")));
  copy->setEnabled(selected);
  QObject::connect(copy, &QAction::triggered, copy, [&editor] { copy_selected_objects(editor); });

  const auto pasted_ids = copied_object_ids();
  const bool can_paste = !pasted_ids.empty();
  const bool can_paste_image = pasted_ids.empty() && paste_image && clipboard_has_image();
  auto* paste = clipboard->addAction(ui_icon(u"clipboard-paste", {16, 16}),
                               QStringLiteral("Paste"));
  paste->setEnabled(can_paste || can_paste_image);
  paste->setToolTip(attribute_tooltip(QStringLiteral("PasteObjectsMenuAction")));
  QObject::connect(paste, &QAction::triggered, paste,
      [&editor, changed, failed, paste_image, can_paste_image] {
        if (can_paste_image) { paste_image(); return; }
        const auto result = paste_copied_objects(editor);
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });

  auto* duplicate = clipboard->addAction(ui_icon(u"copy-plus", {16, 16}),
                                   QStringLiteral("Duplicate"));
  duplicate->setEnabled(selected);
  QObject::connect(duplicate, &QAction::triggered, duplicate,
      [&editor, changed, failed] {
        const auto result = editor.hierarchy.duplicate_selection();
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });

  auto* instance = clipboard->addAction(ui_icon(u"copy", {16, 16}),
                                  QStringLiteral("Create Instance"));
  instance->setEnabled(visual);
  QObject::connect(instance, &QAction::triggered, instance,
      [&editor, changed, failed] {
        const auto result = editor.creation.create_instance();
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });
  menu.addSeparator();
  add_mask_action(menu, editor, changed, failed, false);
  // One Alpha Mask per selected object, the sibling directly below its source.
  const auto masked = selected_visual_objects(editor);
  auto* mask = menu.addAction(ui_icon(u"mask", {16, 16}),
      masked.size() > 1 ? QStringLiteral("Create Masks from Objects") : QStringLiteral("Create Mask from Object"));
  mask->setObjectName(QStringLiteral("CreateMaskFromObject"));
  mask->setEnabled(selection_can_create_mask(editor));
  QObject::connect(mask, &QAction::triggered, mask,
      [&editor, changed, failed] {
        const auto result = editor.masks.create_from_selection();
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });
  // Linked Masks share their master's settings and Mask FX until made unique.
  std::vector<core::Uuid> linked;
  for (const auto& id : masked)
    if (const auto* selected_mask = editor.session.document().masks.find(id); selected_mask && selected_mask->link)
      linked.push_back(id);
  if (!linked.empty()) {
    auto* unique = menu.addAction(ui_icon(u"unlink", {16, 16}), QStringLiteral("Make Mask Unique"));
    unique->setObjectName(QStringLiteral("MakeMaskUnique"));
    QObject::connect(unique, &QAction::triggered, unique, [&editor, changed, failed, linked] {
      const auto result = editor.masks.make_unique(linked);
      if (!result.ok) failed(QString::fromStdString(result.message));
      else changed();
    });
  }
  std::vector<core::Uuid> live_paints;
  for (const auto& id : masked)
    if (const auto* group = editor.session.document().find_group(id); group && group->live_paint) live_paints.push_back(id);
  if (!live_paints.empty()) {
    auto* expand = menu.addAction(QStringLiteral("Expand Live Fill"));
    expand->setObjectName(QStringLiteral("ExpandLivePaintAction"));
    expand->setToolTip(QStringLiteral("Turn the fills, and the area under the Live Fill, into ordinary paths below the line art"));
    QObject::connect(expand, &QAction::triggered, expand, [&editor, changed, failed, live_paints] {
      const auto result = editor.paint_layers.expand_live_paint(live_paints);
      if (!result.ok) failed(QString::fromStdString(result.message));
      else changed();
    });
  }
  if (!editor.drawing_layers.selected_drawing_layers().empty()) {
    auto* color = menu.addAction(QStringLiteral("Add Color Sublayer"));
    color->setObjectName(QStringLiteral("AddColorSublayerAction"));
    color->setToolTip(QStringLiteral("Add a Color layer below each drawing's line art, which becomes Fill Reference"));
    QObject::connect(color, &QAction::triggered, color, [&editor, changed, failed] {
      const auto result = editor.drawing_layers.add_color_sublayers();
      if (!result.ok) failed(QString::fromStdString(result.message));
      else changed();
    });
  }
  menu.addSeparator();
  auto* graph = menu.addAction(QStringLiteral("Add Node Graph")); graph->setEnabled(visual);
  QObject::connect(graph, &QAction::triggered, graph, [&editor, changed, failed] {
    const auto result = editor.node_graphs.add_node_graphs(); if (!result.ok) failed(QString::fromStdString(result.message)); else changed();
  });
  if (physics_menu) menu.addMenu(physics_menu)->setEnabled(visual);
  if (constraints_menu) menu.addMenu(constraints_menu)->setEnabled(visual);
  add_animation_menu(menu, editor, changed, failed);
  add_composition_commands(menu, editor, changed, failed, std::move(frame_source));
  const bool one_instance = editor.session.selection().ordered.size() == 1 &&
      editor.session.document().find_instance(editor.session.selection().ordered.front());
  auto* make_master = menu.addAction(QStringLiteral("Make Master"));
  make_master->setVisible(one_instance);
  QObject::connect(make_master, &QAction::triggered, make_master,
      [&editor, changed, failed] {
        const auto result = editor.hierarchy.make_instance_master(
            editor.session.selection().ordered.front());
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });

  menu.addSeparator();
  auto* remove = menu.addAction(ui_icon(u"trash-2", {16, 16}, "#C06560"),
                                QStringLiteral("Delete"));
  remove->setObjectName(QStringLiteral("DeleteObjectMenuAction"));
  remove->setEnabled(selected);
  QObject::connect(remove, &QAction::triggered, remove,
      [&editor, changed, failed] {
        const auto result = editor.hierarchy.delete_selection();
        if (!result.ok) failed(QString::fromStdString(result.message));
        else changed();
      });
}

}  // namespace vecto::ui::windows
