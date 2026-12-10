#include "../windows/drawing_flip.hpp"
#include "tool_rail.hpp"

#include "../windows/blob_knife_tool_flyout.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/flyout_tool_button.hpp"
#include "../windows/primitive_catalog_popup.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/rail_swatch_palette.hpp"
#include "../windows/text_tool_flyout.hpp"
#include "../windows/tool_rail_layout.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/application/workspace.hpp"
#include "vecto/core/editor.hpp"

#include <QtCore/QTimer>
#include <QtGui/QAction>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>

#include <algorithm>

namespace vecto_desktop {

using namespace vecto::ui::windows;

ToolRail::ToolRail(DesktopShell& shell, QAction* create_rectangle_action, QAction* create_background_action,
                   const std::array<QAction*, 29>& primitive_actions,
                   std::function<void()> show_font_manager, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()),
      create_rectangle_action_(create_rectangle_action), create_background_action_(create_background_action),
      primitive_actions_(primitive_actions),
      show_font_manager_(std::move(show_font_manager)), rail_layout_(new ToolRailLayout(this)) {
    setObjectName(QStringLiteral("toolRail"));
  move_tool_ = new QPushButton(QStringLiteral("V"), this);
  move_tool_->setObjectName(QStringLiteral("MoveTool"));
  move_tool_->setCheckable(true);
  set_icon_button(move_tool_, u"rail/move", QStringLiteral("Move / Select (V)"),
                  kToolRailIconSize, true);
  move_tool_->setToolTip(QStringLiteral(
      "Move / Select (V)\nHold V and drag anywhere on the canvas to move the selection"));
  connect(move_tool_, &QPushButton::clicked, this, [this] {
    canvas().activate_move_tool();
    canvas().setFocus(Qt::ShortcutFocusReason);
  });
  move_tool_->setGeometry(4, 8, 40, 36);
  node_tool_ = new QPushButton(QStringLiteral("A"), this);
  node_tool_->setObjectName(QStringLiteral("NodeTool"));
  node_tool_->setCheckable(true);
  set_icon_button(node_tool_, u"rail/node", QStringLiteral("Node tool (A)"),
                  kToolRailIconSize, true);
  node_tool_->setGeometry(4, 48, 40, 36);
  connect(node_tool_, &QPushButton::clicked, this, [this] {
    canvas().activate_node_tool(); canvas().setFocus(Qt::ShortcutFocusReason);
  });
  corner_tool_ = new QPushButton(QStringLiteral("X"), this);
  corner_tool_->setObjectName(QStringLiteral("CornerTool"));
  corner_tool_->setCheckable(true);
  set_icon_button(corner_tool_, u"rail/corner", QStringLiteral("Corner tool (X)"),
                  kToolRailIconSize, true);
  corner_tool_->setAccessibleName(QStringLiteral("Live Corner tool"));
  corner_tool_->setGeometry(4, 128, 40, 36);
  connect(corner_tool_, &QPushButton::clicked, this, [this] {
    canvas().activate_corner_tool(); canvas().setFocus(Qt::ShortcutFocusReason);
  });
  auto *node_separator = new QFrame(this);
  node_separator->setObjectName(QStringLiteral("NodeToolSeparator"));
  node_separator->setStyleSheet(QStringLiteral("background:#323539;border:none;"));
  node_separator->setGeometry(10, 170, 28, 1);

  pen_tool_ = new QPushButton(QStringLiteral("P"), this);
  pen_tool_->setObjectName(QStringLiteral("PenTool"));
  pen_tool_->setCheckable(true);
  set_icon_button(pen_tool_, u"rail/pen", QStringLiteral(
      "Pen tool (P) · Bend: drag segment · Insert: click segment · Move: drag/Arrows · Remove: Ctrl+click/Delete"),
      kToolRailIconSize, true);
  pen_tool_->setAccessibleName(QStringLiteral("Pen tool"));
  pen_tool_->setGeometry(4, 178, 40, 36);

  pencil_tool_ = new QPushButton(QStringLiteral("N"), this);
  pencil_tool_->setObjectName(QStringLiteral("PencilTool"));
  pencil_tool_->setCheckable(true);
  set_icon_button(pencil_tool_, u"rail/pencil",
                  QStringLiteral("Pencil tool (N) · drag to draw a fitted editable curve"),
                  kToolRailIconSize, true);
  pencil_tool_->setAccessibleName(QStringLiteral("Pencil tool"));
  pencil_tool_->setGeometry(4, 218, 40, 36);
  paint_brush_tool_ = new QPushButton(this);
  paint_brush_tool_->setObjectName(QStringLiteral("PaintBrushTool"));
  paint_brush_tool_->setCheckable(true);
  set_icon_button(paint_brush_tool_, u"rail/paint-brush",
                  QStringLiteral("Paint Brush · paint on the selected Paint Layer or create one on the first stroke"),
                  kToolRailIconSize, true);
  paint_brush_tool_->setAccessibleName(QStringLiteral("Paint Brush tool"));
  paint_brush_tool_->setGeometry(4, 258, 40, 36);
  fill_tool_ = new QPushButton(this);
  fill_tool_->setObjectName(QStringLiteral("FillTool"));
  fill_tool_->setCheckable(true);
  set_icon_button(fill_tool_, u"rail/fill",
                  QStringLiteral("Fill (Shift+G) · fill a region of the Paint Layer, closing gaps in line art; with no layer selected, clicking a shape or the background makes a filled Paint Layer"),
                  kToolRailIconSize, true);
  fill_tool_->setAccessibleName(QStringLiteral("Fill tool"));
  fill_tool_->setGeometry(4, 298, 40, 36);
  blob_knife_tool_ = new BlobKnifeToolFlyout(
      [this] { canvas().activate_blob_brush_tool(); canvas().setFocus(Qt::ShortcutFocusReason); },
      [this] { canvas().activate_knife_tool(); canvas().setFocus(Qt::ShortcutFocusReason); },
      [this] { canvas().activate_twirl_tool(); canvas().setFocus(Qt::ShortcutFocusReason); }, this);
  blob_knife_tool_->setAccessibleName(QStringLiteral("Blob Brush, Knife and Twirl tools"));
  blob_knife_tool_->setGeometry(4, 628, 40, 36);
  stroke_width_tool_ = new QPushButton(this);
  stroke_width_tool_->setObjectName(QStringLiteral("StrokeWidthTool"));
  stroke_width_tool_->setCheckable(true);
  set_icon_button(stroke_width_tool_, u"rail/stroke-width",
                  QStringLiteral("Stroke Width · drag any curve to vary its stroke width"), kToolRailIconSize, true);
  stroke_width_tool_->setAccessibleName(QStringLiteral("Stroke Width tool"));
  stroke_width_tool_->setGeometry(4, 338, 40, 36);
  connect(stroke_width_tool_, &QPushButton::clicked, this, [this] {
    canvas().activate_stroke_width_tool(); canvas().setFocus(Qt::ShortcutFocusReason);
  });
  text_tool_ = new TextToolFlyout(
      [this] { canvas().activate_text_tool(); canvas().setFocus(Qt::ShortcutFocusReason); },
      [this] { canvas().activate_artistic_text_tool(); canvas().setFocus(Qt::ShortcutFocusReason); },
      [this] { show_font_manager_(); }, this);
  text_tool_->setGeometry(4, 468, 40, 36);
  gradient_tool_ = new QPushButton(QStringLiteral("G"), this);
  gradient_tool_->setObjectName(QStringLiteral("GradientTool"));
  gradient_tool_->setCheckable(true);
  set_icon_button(gradient_tool_, u"rail/gradient",
                  QStringLiteral("Gradient fill tool (G) · drag to set start and end"),
                  kToolRailIconSize, true);
  gradient_tool_->setGeometry(4, 508, 40, 36);
  blend_tool_ = new QPushButton(QStringLiteral("W"), this);
  blend_tool_->setObjectName(QStringLiteral("BlendTool"));
  blend_tool_->setCheckable(true);
  set_icon_button(blend_tool_, u"rail/blend",
                  QStringLiteral("Blend tool · click two geometry objects"),
                  kToolRailIconSize, true);
  blend_tool_->setGeometry(4, 548, 40, 36);
  connect(blend_tool_, &QPushButton::clicked, this, [this](bool checked) {
    if (checked) canvas().activate_blend_tool();
    else canvas().cancel_blend_tool();
    canvas().setFocus(Qt::ShortcutFocusReason);
  });
  point_cloud_tool_ = new QPushButton(QStringLiteral("Q"), this);
  point_cloud_tool_->setObjectName(QStringLiteral("PointCloudTool"));
  point_cloud_tool_->setCheckable(true);
  set_icon_button(point_cloud_tool_, u"rail/point-cloud",
                  QStringLiteral("Point Cloud paint tool"),
                  kToolRailIconSize, true);
  point_cloud_tool_->setGeometry(4, 588, 40, 36);
  connect(point_cloud_tool_, &QPushButton::clicked, this, [this](bool checked) {
    if (!checked) {
      canvas().activate_move_tool();
    } else {
      const auto* selected = editor_.session.selection().primary
          ? editor_.session.document().find_point_cloud(*editor_.session.selection().primary)
          : nullptr;
      if (!selected) {
        const auto result = editor_.creation.create_point_cloud(
            vecto::core::CreationMode::normal);
        if (!result.ok) {
          command_failed(QString::fromStdString(result.message));
          sync_panels();
          return;
        }
        canvas().submit_scene();
        sync_panels();
      }
      canvas().activate_point_cloud_tool();
    }
    canvas().setFocus(Qt::ShortcutFocusReason);
  });
  shape_tool_ = new FlyoutToolButton(this);
  shape_tool_->setObjectName(QStringLiteral("ShapeFlyoutTool"));
  set_icon_button(shape_tool_, u"rail/shapes", QStringLiteral("Shapes"),
                  kToolRailIconSize, true);
  shape_tool_->setGeometry(4, 418, 40, 36);
  // A quick click arms the remembered drawing tool. A short hold, or the
  // bottom-corner flyout zone, opens the drag-and-release catalog.
  shape_tool_->setPopupMode(QToolButton::DelayedPopup);
  shape_menu_ = new QMenu(shape_tool_);
  shape_menu_->setObjectName(QStringLiteral("ShapeFlyoutMenu"));
  shape_menu_->setAccessibleName(QStringLiteral("Shape creation flyout"));
  shape_menu_->setStyleSheet(QStringLiteral("QMenu{icon-size:22px;}"));
  shape_menu_->addSection(QStringLiteral("Basic Geometry"));
  shape_menu_->addAction(create_rectangle_action_);
  shape_menu_->addAction(create_background_action_);
  for (const auto index : {0, 4, 6, 8, 12, 13})
    shape_menu_->addAction(primitive_actions_[static_cast<std::size_t>(index)]);
  shape_menu_->addSection(QStringLiteral("Radial && Angular"));
  for (const auto index : {1, 2, 3, 5, 10, 11, 21})
    shape_menu_->addAction(primitive_actions_[static_cast<std::size_t>(index)]);
  shape_menu_->addSection(QStringLiteral("Technical && Diagram"));
  for (const auto index : {7, 9, 20, 24, 26})
    shape_menu_->addAction(primitive_actions_[static_cast<std::size_t>(index)]);
  shape_menu_->addSection(QStringLiteral("Symbols && Organic"));
  for (const auto index : {14, 15, 16, 17, 18, 19})
    shape_menu_->addAction(primitive_actions_[static_cast<std::size_t>(index)]);
  primitive_catalog_ = new PrimitiveCatalogPopup(
      create_rectangle_action_, create_background_action_, primitive_actions_, parentWidget());
  primitive_catalog_->setClosedCallback([this] { shape_tool_->catalogClosed(); });
  shape_tool_->setCatalogPopup([this] { primitive_catalog_->showBeside(shape_tool_); });
  shape_tool_->setDefaultAction(create_rectangle_action_);
  connect(shape_menu_, &QMenu::aboutToShow, this, [this] {
    QTimer::singleShot(0, shape_menu_, [this] {
      shape_menu_->move(shape_tool_->mapToGlobal(
          QPoint(shape_tool_->width() + 4, 0)));
    });
  });
  connect(create_rectangle_action_, &QAction::triggered, this, [this] {
    if (canvas().primitive_tool_active()) canvas().activate_move_tool();
    shape_tool_->setDefaultAction(create_rectangle_action_);
    set_icon_button(shape_tool_, u"rail/shape-rectangle", QStringLiteral("Shapes · Rectangle"),
                    kToolRailIconSize, true);
  });
  static constexpr std::array<const char16_t*, 29> shape_icons{
      u"rail/shape-circle", u"rail/shape-arc", u"rail/shape-pie", u"rail/shape-star",
      u"rail/shape-polygon", u"rail/shape-donut", u"rail/shape-line", u"rail/shape-arrow",
      u"rail/shape-capsule", u"rail/shape-cross", u"rail/shape-spiral", u"rail/shape-gear",
      u"rail/shape-trapezoid", u"rail/shape-parallelogram", u"rail/shape-speech-bubble", u"rail/shape-heart",
      u"rail/shape-cloud", u"rail/shape-crescent", u"rail/shape-teardrop", u"rail/shape-tetromino",
      u"rail/shape-rose", u"rail/shape-maurer-rose", u"rail/shape-lissajous", u"rail/shape-hypocycloid",
      u"rail/shape-fractal-curve", u"rail/shape-pattern-grid", u"rail/shape-qr-code", u"rail/shape-barcode", u"rail/shape-line-grid"};
  static constexpr std::array<const char*, 29> shape_names{
      "Circle", "Arc", "Pie", "Star", "Polygon", "Donut", "Line", "Arrow",
      "Capsule", "Cross", "Spiral", "Gear", "Trapezoid", "Parallelogram",
      "Speech Bubble", "Heart", "Cloud", "Crescent", "Teardrop", "Tetromino", "Rose", "Maurer Rose", "Lissajous", "Hypocycloid", "Fractal Curve", "Pattern Grid", "QR Code", "Barcode", "Line Grid"};
  for (std::size_t index = 0; index < primitive_actions_.size(); ++index) {
    connect(primitive_actions_[index], &QAction::triggered, this, [this, index] {
      if (canvas().primitive_tool_active()) canvas().activate_move_tool();
      shape_tool_->setDefaultAction(primitive_actions_[index]);
      set_icon_button(shape_tool_, QStringView(shape_icons[index]),
                      QStringLiteral("Shapes · ") + QString::fromLatin1(shape_names[index]),
                      kToolRailIconSize, true);
      if (std::string_view(shape_names[index]) == "Barcode") {
        bind_attribute_help(shape_tool_, QStringLiteral("barcode.create"));
      } else {
        clear_attribute_help(shape_tool_);
      }
    });
  }
  const auto activate_shape = [this](QAction* action, Qt::KeyboardModifiers modifiers) {
    // The Background action creates through Create › Primitives' handler, which
    // reads the held modifiers; the remembered drawing tool stays as it was.
    if (action == create_background_action_) {
      if (canvas().primitive_tool_active()) canvas().activate_move_tool();
      action->trigger();
      return;
    }
    vecto::core::NodeKind kind = vecto::core::NodeKind::rectangle;
    const char16_t* icon = u"rail/shape-rectangle";
    QString name = QStringLiteral("Rectangle");
    if (action != create_rectangle_action_) {
      const auto found = std::ranges::find(primitive_actions_, action);
      if (found == primitive_actions_.end()) return;
      const auto index = static_cast<std::size_t>(found - primitive_actions_.begin());
      kind = static_cast<vecto::core::NodeKind>(static_cast<unsigned>(vecto::core::NodeKind::circle) + index);
      icon = shape_icons[index]; name = QString::fromLatin1(shape_names[index]);
    }
    shape_tool_->setDefaultAction(action);
    set_icon_button(shape_tool_, QStringView(icon), QStringLiteral("Shapes · ") + name,
                    kToolRailIconSize, true);
    if (kind == vecto::core::NodeKind::barcode) {
      bind_attribute_help(shape_tool_, QStringLiteral("barcode.create"));
    } else {
      clear_attribute_help(shape_tool_);
    }
    if (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier)) {
      if (canvas().primitive_tool_active()) canvas().activate_move_tool();
      const auto mode = modifiers.testFlag(Qt::ShiftModifier) ? vecto::core::CreationMode::child
          : modifiers.testFlag(Qt::AltModifier) ? vecto::core::CreationMode::parent
          : vecto::core::CreationMode::sibling;
      const auto result = editor_.creation.create_node(kind, mode);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      else {
        editor_.tools.set_canvas_widget_mode(vecto::core::CanvasWidgetMode::parameter_widgets);
        canvas().submit_scene();
        canvas().activate_move_tool(false);
      }
    } else {
      canvas().activate_primitive_tool(kind);
    }
  };
  shape_tool_->setActivationCallback(activate_shape);
  primitive_catalog_->setActivationCallback(activate_shape);

  shape_builder_tool_ = new QPushButton(QStringLiteral("Shift+M"), this);
  shape_builder_tool_->setObjectName(QStringLiteral("ShapeBuilderTool"));
  shape_builder_tool_->setCheckable(true);
  set_icon_button(shape_builder_tool_, u"rail/shape-builder",
                  QStringLiteral("Shape Builder tool (Shift+M)"),
                  kToolRailIconSize, true);
  shape_builder_tool_->setGeometry(4, 378, 40, 36);
  connect(shape_builder_tool_, &QPushButton::clicked, this, [this] {
    canvas().activate_shape_builder_tool();
    canvas().setFocus(Qt::ShortcutFocusReason);
  });
  auto *shape_separator = new QFrame(this);
  shape_separator->setObjectName(QStringLiteral("ShapeToolSeparator"));
  shape_separator->setStyleSheet(QStringLiteral("background:#4B4D49;border:none;"));
  // Match the upper divider's spacing, clear of both button hit areas.
  shape_separator->setGeometry(10, 460, 28, 1);

  pixel_select_tool_ = new QPushButton(this);
  pixel_select_tool_->setObjectName(QStringLiteral("PixelSelectTool"));
  pixel_select_tool_->setCheckable(true);
  pixel_select_tool_->setAccessibleName(QStringLiteral("Pixel Select tool"));
  sync_pixel_select_mode(0);
  pixel_select_tool_->setGeometry(4, 88, 40, 36);
  connect(pixel_select_tool_, &QPushButton::clicked, this, [this] { canvas().activate_pixel_selection_tool(); });
  isolation_tool_ = new FlyoutToolButton(this);
  isolation_tool_->setObjectName(QStringLiteral("CanvasIsolationTool"));
  isolation_tool_->setProperty("railBottom", true);
  isolation_tool_->setGeometry(4, 0, 40, 36);
  auto* isolation_menu = new QMenu(isolation_tool_);
  isolation_menu->setObjectName(QStringLiteral("CanvasIsolationMenu"));
  isolation_menu->setToolTipsVisible(true);
  isolation_tool_->setMenu(isolation_menu);
  using Isolation = vecto::core::CanvasIsolationMode;
  const std::array modes{Isolation::selected, Isolation::hierarchies};
  const std::array names{QStringLiteral("Isolate"), QStringLiteral("Isolate Hierarchy")};
  const std::array ids{QStringLiteral("view.isolate"), QStringLiteral("view.isolate_hierarchy")};
  for (std::size_t i = 0; i < modes.size(); ++i) {
    auto* action = isolation_menu->addAction(names[i]);
    action->setObjectName(ids[i]);
    isolation_actions_[i] = action;
    action->setCheckable(true);
    action->setToolTip(attribute_tooltip(ids[i]));
    connect(action, &QAction::triggered, this, [this, action, mode = modes[i]] {
      if (DrawingFlip::typing(QApplication::focusWidget()) || editor_.session.text_edit()) return;
      isolation_tool_->setDefaultAction(action);
      const auto result = editor_.evaluation.toggle_canvas_isolation(mode);
      if (!result.ok) shell_.show_warning(QString::fromStdString(result.message));
      canvas().submit_scene();
      sync_panels();
    });
  }
  isolation_tool_->setDefaultAction(isolation_actions_[0]);
  isolation_tool_->setCatalogPopup([this, isolation_menu] {
    isolation_menu->popup(isolation_tool_->mapToGlobal(QPoint(isolation_tool_->width() + 5, 0)));
    isolation_menu->setActiveAction(isolation_tool_->defaultAction());
  });
  connect(isolation_menu, &QMenu::aboutToHide, isolation_tool_, [this] {
    isolation_tool_->catalogClosed();
  });
  isolation_tool_->setActivationCallback([](QAction* action, Qt::KeyboardModifiers) {
    if (action) action->trigger();
  });
  // Outside Animation Mode the bottom panel holds only the Node Graph editor and
  // has no strip of its own while collapsed; this rail-foot button expands it.
  bottom_panel_toggle_ = new QPushButton(this);
  bottom_panel_toggle_->setObjectName(QStringLiteral("NodeGraphPanelToggle"));
  bottom_panel_toggle_->setProperty("railBottom", true);
  bottom_panel_toggle_->setGeometry(4, 0, 40, 36);
  set_icon_button(bottom_panel_toggle_, u"panel-bottom-open", QStringLiteral("Expand Node Graph"),
                  kToolRailIconSize, true);
  bind_attribute_help(bottom_panel_toggle_, QStringLiteral("NodeGraphPanelToggle"));
  bottom_panel_toggle_->hide();
  connect(bottom_panel_toggle_, &QPushButton::clicked, this, [this] {
    auto& workspace = shell_.workspace();
    workspace.timeline_expanded = !workspace.timeline_expanded;
    shell_.apply_layout();
    if (!shell_.automated_session()) shell_.persist_layout();
  });
  connect(pen_tool_, &QPushButton::clicked, this, [this] { canvas().activate_pen_tool(); });
  connect(pencil_tool_, &QPushButton::clicked, this,
          [this] { (void)editor_.pencil.set_drawing_brush({}); canvas().activate_pencil_tool(); });
  connect(paint_brush_tool_, &QPushButton::clicked, this,
          [this] { canvas().activate_paint_field_tool(true); });
  connect(gradient_tool_, &QPushButton::clicked, this, [this] { canvas().activate_gradient_tool(); });
  connect(fill_tool_, &QPushButton::clicked, this, [this] {
    canvas().activate_fill_tool(); canvas().setFocus(Qt::ShortcutFocusReason);
  });
}

void ToolRail::sync_tools() {
  const auto& isolation = editor_.evaluation.canvas_isolation();
  const bool can_isolate = !editor_.session.transaction_active() && (isolation.active() ||
      std::ranges::any_of(editor_.session.selection().ordered,
          [&](const auto& id) { return editor_.session.document().object_of(id) != nullptr; }));
  using Isolation = vecto::core::CanvasIsolationMode;
  const std::array modes{Isolation::selected, Isolation::hierarchies};
  const std::array icons{u"rail/isolate", u"rail/isolate-hierarchy"};
  for (std::size_t i = 0; i < modes.size(); ++i) {
    isolation_actions_[i]->setEnabled(can_isolate);
    isolation_actions_[i]->setChecked(isolation.mode == modes[i]);
    isolation_actions_[i]->setIcon(ui_icon(QStringView(icons[i]), kToolRailIconSize));
    if (isolation.mode == modes[i]) isolation_tool_->setDefaultAction(isolation_actions_[i]);
  }
  const bool hierarchy = isolation_tool_->defaultAction() == isolation_actions_[1];
  const auto help = hierarchy ? QStringLiteral("view.isolate_hierarchy") : QStringLiteral("view.isolate");
  set_icon_button(isolation_tool_, QStringView(icons[hierarchy ? 1 : 0]),
                  attribute_tooltip(help), kToolRailIconSize, true);
  isolation_tool_->setAccessibleName(hierarchy ? QStringLiteral("Isolate Hierarchy") : QStringLiteral("Isolate"));
  bind_attribute_help(isolation_tool_, help);
  const bool text_tool_active = canvas().text_tool_active();
  const bool artistic_tool_active = canvas().artistic_text_tool_active();
  const bool node_tool_active = canvas().node_tool_active();
  const bool corner_tool_active = canvas().corner_tool_active();
  const bool pen_tool_active = canvas().pen_tool_active();
  const bool pencil_tool_active = canvas().pencil_tool_active();
  const bool primitive_tool_active = canvas().primitive_tool_active();
  const bool stroke_width_active = canvas().stroke_width_tool_active();
  const bool gradient_active = canvas().gradient_tool_active();
  const bool shape_builder_active = canvas().shape_builder_tool_active();
  const bool paint_active = canvas().paint_field_tool_active();
  const bool fill_active = canvas().fill_tool_active();
  move_tool_->setChecked(canvas().move_tool_active());
  shape_tool_->setCheckable(true);
  shape_tool_->setChecked(primitive_tool_active);
  node_tool_->setChecked(node_tool_active);
  corner_tool_->setChecked(corner_tool_active);
  pen_tool_->setChecked(pen_tool_active);
  pencil_tool_->setChecked(pencil_tool_active && !canvas().knife_tool_active() && !canvas().blob_brush_tool_active() &&
                           !canvas().twirl_tool_active());
  blob_knife_tool_->setActiveTools(canvas().blob_brush_tool_active(), canvas().knife_tool_active(),
                                   canvas().twirl_tool_active());
  stroke_width_tool_->setChecked(stroke_width_active);
  text_tool_->setActiveTools(text_tool_active, artistic_tool_active);
  gradient_tool_->setChecked(gradient_active);
  shape_builder_tool_->setChecked(shape_builder_active);
  point_cloud_tool_->setChecked(canvas().point_cloud_tool_active());
  paint_brush_tool_->setChecked(canvas().paint_brush_tool_active());
  fill_tool_->setChecked(fill_active);
}

void ToolRail::sync_pixel_select_mode(int mode) {
  // The rail shows the active Pixel Select mode's icon, in vecto::core::PixelSelectionShape order.
  static constexpr std::array<const char16_t*, 8> icons{
      u"rail/pixel-select-rectangle", u"rail/pixel-select-ellipse", u"rail/pixel-select-lasso",
      u"rail/pixel-select-polygon", u"rail/pixel-select-color", u"rail/pixel-select-paint",
      u"rail/pixel-select-object", u"rail/pixel-select-magnetic"};
  if (mode < 0 || mode >= static_cast<int>(icons.size())) mode = 0;
  if (mode == pixel_select_mode_) return;
  pixel_select_mode_ = mode;
  set_icon_button(pixel_select_tool_, QStringView(icons[static_cast<std::size_t>(mode)]),
                  QStringLiteral("Pixel Select (M) · geometric, Color Select and Paint Select · transform selections or pixels"),
                  kToolRailIconSize, true);
}

QAction* ToolRail::blob_brush_tool() const noexcept { return blob_knife_tool_->blobBrushAction(); }

QAction* ToolRail::knife_tool() const noexcept { return blob_knife_tool_->knifeAction(); }

void ToolRail::set_orientation(Qt::Orientation orientation) {
  rail_layout_->setOrientation(orientation);
  layout_tools();
}

void ToolRail::layout_tools() {
  rail_layout_->relayout(rail_swatches_);
}

void ToolRail::sync_bottom_panel_toggle(bool shown) {
  bottom_panel_toggle_->setVisible(shown);
}

void ToolRail::set_covered_bottom(int pixels) {
  rail_layout_->setCoveredBottom(pixels);
}

QSize ToolRail::content_size() const {
  return rail_layout_->contentSize();
}

void ToolRail::sync_panels() { shell_.sync_panels({}); }

void ToolRail::command_failed(const QString& error) { shell_.show_warning(error); }

void ToolRail::show_status(const QString& message) { shell_.show_status(message); }

}  // namespace vecto_desktop
