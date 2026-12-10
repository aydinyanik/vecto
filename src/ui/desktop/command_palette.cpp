#include "command_palette.hpp"

#include "header_bar.hpp"
#include "tool_rail.hpp"
#include "../windows/command_search_field.hpp"
#include "../windows/command_search_popup.hpp"
#include "../windows/command_usage.hpp"
#include "../windows/flyout_tool_button.hpp"
#include "../windows/hotkey_preferences.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/blob_knife_tool_flyout.hpp"
#include "../windows/text_tool_flyout.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor.hpp"

#include <QtCore/QHash>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMenuBar>

#include <functional>

namespace vecto_desktop {

using namespace vecto::ui::windows;

CommandPalette::CommandPalette(DesktopShell& shell, QWidget& window)
    : QObject(&window), shell_(shell), window_(window), editor_(shell.editor()) {}

namespace {

QString command_search_text(QString text) {
  text.remove(u'&');
  return text.trimmed();
}

QString command_search_aliases(const QString& title) {
  static const QHash<QString, QString> aliases{
      {QStringLiteral("Rectangle"), QStringLiteral("rect box square")},
      {QStringLiteral("Background"), QStringLiteral("backdrop bg solid fill artboard")},
      {QStringLiteral("Circle"), QStringLiteral("ellipse oval")},
      {QStringLiteral("Pie"), QStringLiteral("sector wedge")},
      {QStringLiteral("Capsule"), QStringLiteral("pill lozenge")},
      {QStringLiteral("Cross"), QStringLiteral("plus")},
      {QStringLiteral("Gear"), QStringLiteral("cog")},
      {QStringLiteral("Speech Bubble"), QStringLiteral("bubble callout")},
      {QStringLiteral("Heart"), QStringLiteral("love")},
      {QStringLiteral("Crescent"), QStringLiteral("moon")},
      {QStringLiteral("Teardrop"), QStringLiteral("drop")},
      {QStringLiteral("Grid"), QStringLiteral("line grid graph paper")},
      {QStringLiteral("Linked Perspective Grid"), QStringLiteral("vanishing point horizon one two three perspective")},
      {QStringLiteral("Linked Plane"), QStringLiteral("perspective surface facade ground offset")},
      {QStringLiteral("Linked Face Group"), QStringLiteral("perspective building balcony depth width height")},
      {QStringLiteral("Fractal Curve"), QStringLiteral("hilbert peano gosper moore sierpinski sierpiński arrowhead dragon twin terdragon levy lévy koch snowflake minkowski space filling fractal")},
      {QStringLiteral("Live Boolean"), QStringLiteral("boolean union subtract intersect")},
      {QStringLiteral("Move / Select"), QStringLiteral("pointer selection")},
      {QStringLiteral("Live Corner"), QStringLiteral("corner radius round")},
      {QStringLiteral("Point Cloud Paint"), QStringLiteral("spray particles scatter")}};
  return aliases.value(title);
}

QString command_search_type_path(QStringList path) {
  if (path.isEmpty()) return QStringLiteral("Commands");
  if (path.front() == QStringLiteral("Create")) path.removeFirst();
  else if (path.front() != QStringLiteral("Tools")) path.prepend(QStringLiteral("Commands"));
  return path.join(QStringLiteral(" → "));
}

QString command_search_kind_name(vecto::core::NodeKind kind) {
  using vecto::core::NodeKind;
  switch (kind) {
    case NodeKind::rectangle: return QStringLiteral("Rectangle");
    case NodeKind::text: return QStringLiteral("Text");
    case NodeKind::group: return QStringLiteral("Null");
    case NodeKind::instance: return QStringLiteral("Instance");
    case NodeKind::bend: return QStringLiteral("Bend modifier");
    case NodeKind::boolean_compound: return QStringLiteral("Live Boolean");
    case NodeKind::circle: return QStringLiteral("Circle");
    case NodeKind::arc: return QStringLiteral("Arc");
    case NodeKind::pie: return QStringLiteral("Pie");
    case NodeKind::star: return QStringLiteral("Star");
    case NodeKind::polygon: return QStringLiteral("Polygon");
    case NodeKind::donut: return QStringLiteral("Donut");
    case NodeKind::line: return QStringLiteral("Line");
    case NodeKind::arrow: return QStringLiteral("Arrow");
    case NodeKind::capsule: return QStringLiteral("Capsule");
    case NodeKind::cross: return QStringLiteral("Cross");
    case NodeKind::spiral: return QStringLiteral("Spiral");
    case NodeKind::gear: return QStringLiteral("Gear");
    case NodeKind::trapezoid: return QStringLiteral("Trapezoid");
    case NodeKind::parallelogram: return QStringLiteral("Parallelogram");
    case NodeKind::speech_bubble: return QStringLiteral("Speech Bubble");
    case NodeKind::heart: return QStringLiteral("Heart");
    case NodeKind::cloud: return QStringLiteral("Cloud");
    case NodeKind::crescent: return QStringLiteral("Crescent");
    case NodeKind::teardrop: return QStringLiteral("Teardrop");
    case NodeKind::tetromino: return QStringLiteral("Tetromino");
    case NodeKind::rose: return QStringLiteral("Rose");
    case NodeKind::maurer_rose: return QStringLiteral("Maurer Rose");
    case NodeKind::lissajous: return QStringLiteral("Lissajous");
    case NodeKind::hypocycloid: return QStringLiteral("Hypocycloid");
    case NodeKind::fractal_curve: return QStringLiteral("Fractal Curve");
    case NodeKind::pattern_grid: return QStringLiteral("Pattern Grid");
    case NodeKind::qr_code: return QStringLiteral("QR Code");
    case NodeKind::barcode: return QStringLiteral("Barcode");
    case NodeKind::grid: return QStringLiteral("Line Grid");
    case NodeKind::background: return QStringLiteral("Background");
    case NodeKind::material: return QStringLiteral("Material");
    case NodeKind::parametric_3d: return QStringLiteral("3D Primitive");
    case NodeKind::path: return QStringLiteral("Curve");
    case NodeKind::generate_modifier: return QStringLiteral("Generate modifier");
    case NodeKind::effector: return QStringLiteral("Effector");
    case NodeKind::field: return QStringLiteral("Field");
    case NodeKind::blend: return QStringLiteral("Blend generator");
    case NodeKind::point_generator: return QStringLiteral("Point Generator");
    case NodeKind::point_cloud: return QStringLiteral("Manual Point Cloud");
    case NodeKind::physics_constraint:
    case NodeKind::image:
    case NodeKind::physics_force:
    case NodeKind::layout:
    case NodeKind::paint_layer:
    case NodeKind::mask: return QStringLiteral("Object");
    case NodeKind::spline_3d: return QStringLiteral("3D Spline");
  }
  return QStringLiteral("Object");
}

QString command_search_scene_type(const vecto::core::Document& document,
                                  const vecto::core::Uuid& id,
                                  vecto::core::NodeKind kind) {
  using vecto::core::GenerateModifierKind;
  using vecto::core::NodeKind;
  switch (kind) {
    case NodeKind::rectangle:
    case NodeKind::circle:
    case NodeKind::arc:
    case NodeKind::pie:
    case NodeKind::star:
    case NodeKind::polygon:
    case NodeKind::donut:
    case NodeKind::line:
    case NodeKind::arrow:
    case NodeKind::capsule:
    case NodeKind::cross:
    case NodeKind::spiral:
    case NodeKind::gear:
    case NodeKind::trapezoid:
    case NodeKind::parallelogram:
    case NodeKind::speech_bubble:
    case NodeKind::heart:
    case NodeKind::cloud:
    case NodeKind::crescent:
    case NodeKind::teardrop:
    case NodeKind::tetromino:
    case NodeKind::rose:
    case NodeKind::maurer_rose:
    case NodeKind::lissajous:
    case NodeKind::hypocycloid:
    case NodeKind::grid: return QStringLiteral("Objects → Primitives");
    case NodeKind::pattern_grid: return QStringLiteral("Objects → Primitives");
    case NodeKind::qr_code: return QStringLiteral("Objects → Primitives");
    case NodeKind::barcode: return QStringLiteral("Objects → Primitives");
    case NodeKind::background: return QStringLiteral("Objects → Primitives");
    case NodeKind::material: return QStringLiteral("Objects → Materials");
    case NodeKind::parametric_3d: return QStringLiteral("Objects → Camera / 3D");
    case NodeKind::text: return QStringLiteral("Objects → Text");
    case NodeKind::path: return QStringLiteral("Objects → Curves");
    case NodeKind::group: return QStringLiteral("Objects → Nulls");
    case NodeKind::instance: return QStringLiteral("Objects → Instances");
    case NodeKind::boolean_compound: return QStringLiteral("Objects → Booleans");
    case NodeKind::bend: return QStringLiteral("Modifiers → Deformation");
    case NodeKind::generate_modifier: {
      const auto* generate = document.find_generate_modifier(id);
      return generate && (clones_child_sources(generate->kind) ||
                          generate->kind == GenerateModifierKind::extrude)
          ? QStringLiteral("Generators") : QStringLiteral("Modifiers → Generate");
    }
    case NodeKind::blend: return QStringLiteral("Generators");
    case NodeKind::effector: return QStringLiteral("Effectors");
    case NodeKind::field: return QStringLiteral("Fields");
    case NodeKind::point_generator: return QStringLiteral("Objects → Generators");
    case NodeKind::point_cloud: return QStringLiteral("Generators → Manual Point Clouds");
    case NodeKind::fractal_curve:
    case NodeKind::physics_constraint:
    case NodeKind::image:
    case NodeKind::physics_force:
    case NodeKind::layout:
    case NodeKind::paint_layer:
    case NodeKind::mask: return QStringLiteral("Objects");
    case NodeKind::spline_3d: return QStringLiteral("Objects → 3D Splines");
  }
  return QStringLiteral("Objects");
}

}  // namespace

std::vector<CommandPaletteEntry> CommandPalette::command_search_entries() {
  using vecto::application::CommandSearchCandidate;
  using vecto::application::CommandSearchKind;
  std::vector<CommandPaletteEntry> entries;
  QSet<QAction*> visited;

  std::function<void(QMenu*, QStringList)> append_menu;
  append_menu = [&](QMenu* menu, QStringList path) {
    if (!menu) return;
    for (auto* action : menu->actions()) {
      if (!action || action->isSeparator()) continue;
      // Recent file entries are documents, not commands; the shortcut catalog
      // leaves them out through the same marker.
      if (action->property("hotkeyExcluded").toBool()) continue;
      const QString title = command_search_text(action->text());
      if (auto* child = action->menu()) {
        auto child_path = path;
        child_path.push_back(title);
        append_menu(child, std::move(child_path));
        continue;
      }
      if (title.isEmpty() || visited.contains(action)) continue;
      visited.insert(action);
      const QString detail = path.join(QStringLiteral(" › "));
      const QString type_path = command_search_type_path(path);
      const QString display_title = !path.isEmpty() && path.front() == QStringLiteral("Create") &&
              !title.startsWith(QStringLiteral("Create "), Qt::CaseInsensitive)
          ? QStringLiteral("Create ") + title : title;
      const QString keywords = QStringList{
          title, action->objectName(), action->toolTip(), detail,
          command_search_aliases(title)}.join(u' ');
      QPointer<QAction> guarded_action{action};
      const QString usage_key = vecto::ui::windows::command_usage_key(*action);
      vecto::ui::windows::track_command_usage(*action);
      entries.push_back({
          CommandSearchCandidate{
              usage_key.toStdString(), display_title.toStdString(),
              detail.toStdString(), keywords.toStdString(), {},
              CommandSearchKind::tool, action->isEnabled(), false,
              type_path.toStdString()},
          action->icon(),
          action->property("commandSearchShortcut").isValid()
              ? action->property("commandSearchShortcut").toString()
              : action->shortcut().toString(QKeySequence::NativeText),
          [guarded_action] {
            if (guarded_action && guarded_action->isEnabled()) guarded_action->trigger();
          }});
    }
  };
  for (auto* root_action : header_->menu_bar()->actions()) {
    if (!root_action || !root_action->menu()) continue;
    append_menu(root_action->menu(), {command_search_text(root_action->text())});
  }

  const auto append_tool = [&](QAbstractButton* button, QString title,
                               QString detail, QString shortcut,
                               QString type_path) {
    if (!button) return;
    const auto binding = hotkeys().binding(button->objectName());
    shortcut = binding.empty() ? QString{} : binding.text();
    QPointer<QAbstractButton> guarded_button{button};
    const QString keywords = QStringList{
        button->objectName(), button->toolTip(), command_search_aliases(title)}.join(u' ');
    const QString usage_key = QStringLiteral("tool:") + button->objectName();
    if (!button->property("commandSearchUsageConnected").toBool()) {
      button->setProperty("commandSearchUsageConnected", true);
      connect(button, &QAbstractButton::clicked, this, [usage_key] {
        vecto::ui::windows::record_command_usage(usage_key);
      });
    }
    entries.push_back({
        CommandSearchCandidate{
            usage_key.toStdString(), title.toStdString(), detail.toStdString(),
            keywords.toStdString(), {}, CommandSearchKind::tool,
            button->isEnabled(), false, type_path.toStdString()},
        button->icon(), std::move(shortcut),
        [guarded_button] {
          if (guarded_button && guarded_button->isEnabled()) guarded_button->click();
        }});
  };
  append_tool(tool_rail_->move_tool(), QStringLiteral("Move / Select Tool"), QStringLiteral("Canvas tool"),
              QStringLiteral("V"), QStringLiteral("Tools → Selection"));
  append_tool(tool_rail_->node_tool(), QStringLiteral("Node Tool"), QStringLiteral("Canvas tool"),
              QStringLiteral("A"), QStringLiteral("Tools → Selection"));
  append_tool(tool_rail_->corner_tool(), QStringLiteral("Live Corner Tool"), QStringLiteral("Canvas tool"),
              QStringLiteral("X"), QStringLiteral("Tools → Selection"));
  append_tool(tool_rail_->pen_tool(), QStringLiteral("Pen Tool"), QStringLiteral("Drawing tool"),
              QStringLiteral("P"), QStringLiteral("Tools → Drawing"));
  append_tool(tool_rail_->pencil_tool(), QStringLiteral("Pencil Tool"), QStringLiteral("Drawing tool"),
              QStringLiteral("N"), QStringLiteral("Tools → Drawing"));
  append_tool(tool_rail_->paint_brush_tool(), QStringLiteral("Paint Brush"), QStringLiteral("Paint Layer brush"),
              {}, QStringLiteral("Tools → Drawing"));
  append_tool(tool_rail_->fill_tool(), QStringLiteral("Fill"), QStringLiteral("Paint bucket flood fill gap closing line art color"),
              QStringLiteral("Shift+G"), QStringLiteral("Tools → Drawing"));
  append_tool(tool_rail_->stroke_width_tool(), QStringLiteral("Stroke Width Tool"), QStringLiteral("Variable stroke width profile"),
              QString{}, QStringLiteral("Tools → Drawing"));
  append_tool(tool_rail_->pixel_select_tool(), QStringLiteral("Pixel Select"), QStringLiteral("Rectangle Ellipse Lasso Polygon Color Select Paint Select selection transform"),
              QStringLiteral("M"), QStringLiteral("Tools → Selection"));
  append_tool(tool_rail_->shape_builder_tool(), QStringLiteral("Shape Builder Tool"),
              QStringLiteral("Drawing tool"), QStringLiteral("Shift+M"),
              QStringLiteral("Tools → Drawing"));
  append_tool(tool_rail_->shape_tool(), QStringLiteral("Shapes Tool"), QStringLiteral("Create current shape"),
              QString{}, QStringLiteral("Tools → Creation"));
  // Explicit actions, not the flyout's remembered default. The shared Font
  // Manager action has already been visited through View and is deduplicated.
  append_menu(tool_rail_->text_tool()->popupMenu(), {QStringLiteral("Tools"), QStringLiteral("Drawing")});
  append_menu(tool_rail_->blob_knife_tool()->popupMenu(), {QStringLiteral("Tools"), QStringLiteral("Drawing")});
  append_tool(tool_rail_->gradient_tool(), QStringLiteral("Gradient Tool"), QStringLiteral("Appearance tool"),
              QStringLiteral("G"), QStringLiteral("Tools → Appearance"));
  append_tool(tool_rail_->blend_tool(), QStringLiteral("Blend Tool"), QStringLiteral("Interactive generator tool"),
              QString{}, QStringLiteral("Tools → Generators"));
  append_tool(tool_rail_->point_cloud_tool(), QStringLiteral("Point Cloud Paint Tool"),
              QStringLiteral("Painting tool"), QString{},
              QStringLiteral("Tools → Painting"));

  const auto& document = editor_.session.document();
  const std::string active_artboard = editor_.session.active_artboard_id().text();
  for (const auto& artboard : document.artboards()) {
    const bool active = artboard.id.text() == active_artboard;
    const QString title = QString::fromStdString(artboard.name);
    const QString detail = active ? QStringLiteral("Artboard · Current artboard")
                                  : QStringLiteral("Artboard");
    const auto id = artboard.id;
    entries.push_back({
        CommandSearchCandidate{
            "scene:" + id.text(), title.toStdString(), detail.toStdString(),
            std::string{"artboard canvas page "} + (active ? "current active" : ""),
            id.text(), CommandSearchKind::scene, true, false,
            std::string{"Scene → Artboards"}},
        ui_icon(u"layers", {16, 16}), {},
        [this, id] { activate_command_search_scene(id); },
        [this, id](bool visible) {
          canvas().set_command_search_preview(visible
              ? std::optional<vecto::core::Uuid>{id} : std::nullopt);
        }});
  }
  for (const auto& id : document.visible_order()) {
    const auto kind = document.node_kind(id);
    const auto* artboard = document.owning_artboard(id);
    if (!kind || !artboard) continue;
    const auto* group = document.find_group(id);
    const QString kind_name = group && group->pattern ? QStringLiteral("Pattern") : command_search_kind_name(*kind);
    const QString artboard_name = QString::fromStdString(artboard->name);
    QString detail = kind_name + QStringLiteral(" · ") + artboard_name;
    QString keywords = kind_name + u' ' + artboard_name;
    if (!document.effective_visibility(id)) {
      detail += QStringLiteral(" · Hidden");
      keywords += QStringLiteral(" hidden invisible");
    }
    if (document.effective_lock(id, vecto::core::LockScope::selection)) {
      detail += QStringLiteral(" · Locked");
      keywords += QStringLiteral(" locked protected");
    }
    const QString title = QString::fromUtf8(document.name_of(id).data(),
                                             static_cast<qsizetype>(document.name_of(id).size()));
    const QString type_path = command_search_scene_type(document, id, *kind);
    entries.push_back({
        CommandSearchCandidate{
            "scene:" + id.text(), title.isEmpty() ? kind_name.toStdString() : title.toStdString(),
            detail.toStdString(), keywords.toStdString(), artboard->id.text(),
            CommandSearchKind::scene, true, false, type_path.toStdString()},
        ui_icon(*kind == vecto::core::NodeKind::text ? u"type" : u"square", {16, 16}),
        {}, [this, id] { activate_command_search_scene(id); },
        [this, id](bool visible) {
          canvas().set_command_search_preview(visible
              ? std::optional<vecto::core::Uuid>{id} : std::nullopt);
        }});
  }
  return entries;
}

void CommandPalette::activate_command_search_scene(const vecto::core::Uuid& id) {
  vecto::core::ActionResult result{true, {}};
  if (editor_.session.document().find_artboard(id)) {
    result = editor_.artboards.activate_artboard(id);
  } else if (const auto* artboard = editor_.session.document().owning_artboard(id)) {
    if (artboard->id != editor_.session.active_artboard_id())
      result = editor_.artboards.activate_artboard(artboard->id);
    if (result.ok) result = editor_.session.set_selection(id);
  } else {
    result = {false, "Scene item is no longer available"};
  }
  if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
  canvas().submit_scene();
  sync_panels();
}

void CommandPalette::create(HeaderBar& header, ToolRail& tool_rail) {
  header_ = &header;
  tool_rail_ = &tool_rail;
  header_->search()->setPlaceholderText(QStringLiteral("Search scene and tools   Ctrl+K"));
  header_->search()->setClearButtonEnabled(true);
  command_search_ = new CommandSearchPopup(
      *header_->search(), [this] { return command_search_entries(); },
      [this](bool visible) {
        if (!visible) {
          apply_layout();
#ifdef Q_OS_LINUX
          // Uncovering the native canvas does not submit a Vulkan frame. Let
          // Qt finish removing the panel before restoring the current scene.
          QTimer::singleShot(0, &canvas(), [this] { canvas().submit_scene(); });
#endif
        }
      }, &window_);
  // Connect usage telemetry to canonical actions/buttons before the palette is
  // first opened, so menu, shortcut, and tool-rail activation all count.
  (void)command_search_entries();
  command_search_->setActiveArtboard(editor_.session.active_artboard_id().text());
}

}  // namespace vecto_desktop
