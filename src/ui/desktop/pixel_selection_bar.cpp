#include "../windows/inspector_refresh.hpp"
#include "pixel_selection_bar.hpp"
#include "content_fill_popup.hpp"
#include "pixel_refine_section.hpp"
#include "pixel_saved_selection_dialogs.hpp"
#include "splat_mesh_actions.hpp"
#include "../windows/window_header.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/attribute_tooltips.hpp"
#include "../windows/matte_model_install.hpp"

#include "../numeric_field.hpp"
#include "../windows/menu_button.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace vecto_desktop {

using namespace vecto::ui::windows;

PixelSelectionBar::PixelSelectionBar(DesktopShell& shell, std::function<void()> refresh_context, QWidget* parent)
    : QScrollArea(parent), editor_(shell.editor()), canvas_(&shell.canvas()),
      refresh_context_(std::move(refresh_context)) {

  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setObjectName(QStringLiteral("PixelSelectionContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  auto* content = new QWidget(this);
  auto* top = new QHBoxLayout(content);
  top->setContentsMargins(4, 4, 4, 4); top->setSpacing(6);
  auto* bottom = top;
  setWidget(content);
  const auto combo = [&](const QString& name, const QStringList& labels, QHBoxLayout* row) {
    auto* box = new QComboBox(content);
    box->setObjectName(name); box->setAccessibleName(name); box->setToolTip(name);
    box->addItems(labels); box->setMinimumWidth(100); row->addWidget(box); return box;
  };
  // Mode order matches vecto::core::PixelSelectionShape; the button id is the enum value.
  // Modes with a help ID take their tooltip from the help catalog.
  struct Mode final {
    const char* icon;
    const char* name;
    const char* tooltip;
    const char* help;
  };
  static constexpr std::array<Mode, 8> modes{{
      {"rail/pixel-select-rectangle", "Rectangle", "Rectangle Select · drag a box", nullptr},
      {"rail/pixel-select-ellipse", "Ellipse", "Ellipse Select · drag an ellipse", nullptr},
      {"rail/pixel-select-lasso", "Lasso", "Lasso Select · drag a freehand outline", nullptr},
      {"rail/pixel-select-polygon", "Polygon", "Polygon Select · click vertices · right-click closes · Backspace removes the last point", nullptr},
      {"rail/pixel-select-color", "ColorSelect", "Color Select · click to select similar color by Tolerance", nullptr},
      {"rail/pixel-select-paint", "QuickSelect", "Quick Select", "PixelSelectionModeQuickSelect"},
      {"rail/pixel-select-object", "Object", "Object Select", "PixelSelectionModeObject"},
      {"rail/pixel-select-magnetic", "MagneticLasso", "Magnetic Lasso", "PixelSelectionModeMagneticLasso"}}};
  auto* mode_group = new QWidget(content);
  mode_group->setObjectName(QStringLiteral("PixelSelectionModes"));
  mode_group->setAccessibleName(QStringLiteral("Pixel Selection Mode"));
  auto* mode_row = new QHBoxLayout(mode_group);
  mode_row->setContentsMargins(0, 0, 0, 0); mode_row->setSpacing(2);
  auto* shape = new QButtonGroup(mode_group);
  for (int index = 0; index < static_cast<int>(modes.size()); ++index) {
    const auto& [icon, name, tooltip, help] = modes[static_cast<std::size_t>(index)];
    auto* mode = new QPushButton(mode_group);
    mode->setObjectName(QStringLiteral("PixelSelectionMode") + QString::fromLatin1(name));
    mode->setCheckable(true); mode->setFixedSize(34, 32);
    set_icon_button(mode, QString::fromLatin1(icon), QString::fromUtf8(tooltip), kToolRailIconSize, true);
    if (help) bind_attribute_help(mode, QString::fromLatin1(help), {}, QString::fromUtf8(tooltip));
    shape->addButton(mode, index); mode_row->addWidget(mode);
  }
  top->addWidget(mode_group);
  auto* combine = combo(QStringLiteral("Selection Combination"), {"Replace", "Add", "Subtract", "Intersect"}, top);
  combine->setToolTip(QStringLiteral("Shift adds · Alt subtracts · Shift+Alt intersects"));
  // A selected Gaussian Splat: the shapes select its points and the bar shows only what applies
  // to them, with Mesh Selected and Mesh All (gaussian-splats.md section 12).
  auto* mesh_actions = new SplatMeshActions(
      editor_, [shell = &shell](const QString& message) { shell->show_warning(message); },
      [this] { refresh_values_(); }, content);
  top->addWidget(mesh_actions);
  const auto number = [&](const QString& label, double max, const QString& suffix) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(content);
    field->setFieldLabel(label); field->setAccessibleName(label); field->setObjectName("PixelSelection" + label);
    field->setRange(0, max); field->setDecimals(0); field->setSingleStep(1); field->setScrubStep(1);
    field->setSuffix(suffix); field->setFixedWidth(130); top->addWidget(field); return field;
  };
  auto* tolerance = number(QStringLiteral("Tolerance"), 100, QStringLiteral("%")); tolerance->setDefaultValue(12);
  tolerance->setDecimals(1);
  bind_attribute_help(tolerance, QStringLiteral("PixelSelectionTolerance"));
  // Color Select: a soft band past the Tolerance, and what it matches.
  auto* falloff = number(QStringLiteral("Falloff"), 100, QStringLiteral("%"));
  falloff->setDefaultValue(0);
  falloff->setDecimals(1);
  bind_attribute_help(falloff, QStringLiteral("PixelSelectionFalloff"));
  // Order matches vecto::core::PixelColorRange.
  auto* range = combo(QStringLiteral("Color Range"), {"Sampled Colors", "Highlights", "Midtones", "Shadows", "Skin Tones"}, top);
  bind_attribute_help(range, QStringLiteral("PixelSelectionColorRange"));
  // Order matches FillSample, as on the Fill bar.
  auto* sample = combo(QStringLiteral("Sample"), {"Reference Layers", "Current Layer", "All Visible"}, top);
  bind_attribute_help(sample, QStringLiteral("PixelSelectionSample"));
  // Wide enough for their longest item plus the themed arrow, so no label is cut.
  for (auto* box : {range, sample}) {
    int widest = 0;
    for (int item = 0; item < box->count(); ++item)
      widest = std::max(widest, box->fontMetrics().horizontalAdvance(box->itemText(item)));
    box->setMinimumWidth(widest + 44);
  }
  auto* diameter = number(QStringLiteral("Diameter"), 2048, QStringLiteral(" px")); diameter->setMinimum(1); diameter->setDefaultValue(32);
  diameter->setDecimals(2);
  auto* feather = number(QStringLiteral("Feather"), 256, QStringLiteral(" px")); feather->setDefaultValue(0);
  // Magnetic Lasso: edge search width and anchor frequency.
  auto* edge_width = number(QStringLiteral("Width"), 256, QStringLiteral(" px"));
  edge_width->setMinimum(1);
  edge_width->setDefaultValue(10);
  edge_width->setDecimals(2);
  bind_attribute_help(edge_width, QStringLiteral("PixelSelectionWidth"));
  auto* frequency = number(QStringLiteral("Frequency"), 100, QString());
  frequency->setDefaultValue(57);
  frequency->setDecimals(1);
  bind_attribute_help(frequency, QStringLiteral("PixelSelectionFrequency"));
  auto* antialias = new QCheckBox(QStringLiteral("Anti-alias"), content); top->addWidget(antialias);
  auto* contiguous = new QCheckBox(QStringLiteral("Contiguous"), content); top->addWidget(contiguous);
  // Object Select and Select Subject use the optional AI model when installed.
  auto* install_ai = new QPushButton(QStringLiteral("Install AI…"), content);
  install_ai->setObjectName(QStringLiteral("PixelSelectionInstallAI"));
  bind_attribute_help(install_ai, QStringLiteral("PixelSelectionInstallAI"));
  top->addWidget(install_ai);
  connect(install_ai, &QPushButton::clicked, this, [this] {
    install_matte_segmentation_model_interactively(this, [guard = QPointer<PixelSelectionBar>(this)](bool) {
      if (guard) guard->refresh_values_();
    });
  });
  const auto update = [this, shape, combine, tolerance, falloff, range, sample, diameter, feather, edge_width, frequency,
                       antialias, contiguous] {
    auto options = canvas_->pixel_selection_options();
    options.shape = static_cast<vecto::core::PixelSelectionShape>(shape->checkedId());
    options.combine = static_cast<vecto::core::PixelSelectionCombine>(combine->currentIndex());
    options.tolerance = tolerance->value()/100; options.diameter = diameter->value(); options.feather = static_cast<int>(feather->value());
    options.falloff = falloff->value() / 100;
    options.color_range = static_cast<vecto::core::PixelColorRange>(range->currentIndex());
    options.sample = static_cast<FillSample>(sample->currentIndex());
    options.edge_width = edge_width->value();
    options.frequency = frequency->value();
    options.antialias = antialias->isChecked(); options.contiguous = contiguous->isChecked();
    canvas_->set_pixel_selection_options(options); refresh_context_();
  };
  connect(shape, &QButtonGroup::idClicked, this, [this, update] {
    update(); canvas_->activate_pixel_selection_tool();
  });
  for (auto* box : {combine, range, sample}) connect(box, &QComboBox::currentIndexChanged, this, update);
  for (auto* field : {tolerance, falloff, diameter, feather, edge_width, frequency})
    connect(field, &QDoubleSpinBox::valueChanged, this, update);
  for (auto* check : {antialias, contiguous}) connect(check, &QCheckBox::toggled, this, update);
  auto* selection = new MenuButton(content);
  selection->setText(QStringLiteral("Selection"));
  auto* menu = new QMenu(selection); selection->setMenu(menu); bottom->addWidget(selection);
  const auto command = [&](const QString& label, const QString& id) {
    connect(menu->addAction(label), &QAction::triggered, this, [this, id] { canvas_->pixel_selection_command(id); });
  };
  command(QStringLiteral("Select All Pixels    Ctrl+A"), "all");
  command(QStringLiteral("Deselect    Ctrl+D"), "none");
  command(QStringLiteral("Reselect    Ctrl+Shift+D"), "reselect");
  command(QStringLiteral("Invert    Ctrl+Shift+I"), "invert");
  command(QStringLiteral("Select Subject"), "subject");
  command(QStringLiteral("Mask Layer from Selection"), "mask");
  // Selection from Field: every Field in the document, listed when the menu opens.
  auto* from_field = menu->addMenu(QStringLiteral("Selection from Field"));
  from_field->setObjectName(QStringLiteral("PixelSelectionFromField"));
  from_field->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("PixelSelectionFromField")));
  connect(from_field, &QMenu::aboutToShow, this, [this, from_field] {
    from_field->clear();
    for (const auto& field : editor_.session.document().fields()) {
      auto* action = from_field->addAction(QString::fromStdString(field.name));
      connect(action, &QAction::triggered, this, [this, id = field.id] { canvas_->select_from_field(id); });
    }
    if (from_field->isEmpty()) from_field->addAction(QStringLiteral("No Fields in this document"))->setEnabled(false);
  });
  auto* make_path = menu->addAction(QStringLiteral("Make Path…"));
  make_path->setObjectName(QStringLiteral("PixelSelectionMakePath"));
  make_path->setToolTip(attribute_tooltip(QStringLiteral("PixelSelectionMakePath")));
  menu->setToolTipsVisible(true);
  connect(make_path, &QAction::triggered, this, [this] {
    // Remembered for this run, like the Grow… amounts.
    static double last = 2;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Make Path"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(&dialog);
    field->setObjectName(QStringLiteral("PixelSelectionPathTolerance"));
    field->setFieldLabel(QStringLiteral("Tolerance"));
    field->setRange(.5, 10);
    field->setDecimals(1);
    field->setSingleStep(.5);
    field->setValue(last);
    field->setSuffix(QStringLiteral(" px"));
    field->setDefaultValue(2);
    bind_attribute_help(field, QStringLiteral("PixelSelectionPathTolerance"));
    layout->addWidget(field);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    install_title_bar(dialog, {}, true);
    if (dialog.exec() != QDialog::Accepted) return;
    last = field->value();
    canvas_->make_path_from_selection(last);
  });
  // Saved selections live in the document; Load is available once one exists.
  auto* save_selection = menu->addAction(QStringLiteral("Save Selection…"));
  save_selection->setObjectName(QStringLiteral("PixelSelectionSave"));
  save_selection->setToolTip(attribute_tooltip(QStringLiteral("PixelSelectionSave")));
  connect(save_selection, &QAction::triggered, this, [this] { run_save_selection_dialog(this, editor_, *canvas_); });
  auto* load_selection = menu->addAction(QStringLiteral("Load Selection…"));
  load_selection->setObjectName(QStringLiteral("PixelSelectionLoad"));
  load_selection->setToolTip(attribute_tooltip(QStringLiteral("PixelSelectionLoad")));
  connect(load_selection, &QAction::triggered, this, [this] { run_load_selection_dialog(this, editor_, *canvas_); });
  connect(menu, &QMenu::aboutToShow, this, [this, save_selection, load_selection] {
    save_selection->setEnabled(editor_.paint_layers.pixel_selection_state().active);
    load_selection->setEnabled(!editor_.session.document().saved_pixel_selections().empty());
  });
  menu->addSeparator();
  for (const auto& [label, id] : {std::pair{"Grow…", "grow"}, {"Shrink…", "shrink"}, {"Feather…", "feather"},
                                  {"Smooth…", "smooth"}, {"Border…", "border"}}) {
    connect(menu->addAction(QString::fromUtf8(label)), &QAction::triggered, this, [this, id, label] {
      // Each command remembers its last amount for this run.
      static std::array<double, 5> last{1, 1, 1, 1, 1};
      const auto slot = std::string_view(id) == "grow" ? 0 : std::string_view(id) == "shrink" ? 1
                      : std::string_view(id) == "feather" ? 2 : std::string_view(id) == "smooth" ? 3 : 4;
      QDialog dialog(this);
      // "Grow…" becomes "Grow Selection".
      dialog.setWindowTitle(QString::fromUtf8(label).chopped(1) + QStringLiteral(" Selection"));
      auto* layout = new QVBoxLayout(&dialog);
      auto* field = new vecto::ui::ScrubbableDoubleSpinBox(&dialog);
      // Border sets the band's width; the others a radius. Both are round, in layer pixels.
      field->setFieldLabel(std::string_view(id) == "border" ? QStringLiteral("Width") : QStringLiteral("Radius"));
      field->setRange(1, vecto::core::kMaximumSelectionRefineRadius); field->setDecimals(0);
      field->setValue(last[std::size_t(slot)]); field->setSuffix(QStringLiteral(" px")); field->setDefaultValue(1);
      bind_attribute_help(field, QStringLiteral("PixelSelectionModifyRadius"));
      layout->addWidget(field);
      auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
      layout->addWidget(buttons);
      connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
      connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
      install_title_bar(dialog, {}, true);
      if (dialog.exec() != QDialog::Accepted) return;
      last[std::size_t(slot)] = field->value();
      canvas_->pixel_selection_command(QString::fromUtf8(id), static_cast<int>(field->value()));
    });
  }
  auto* display = combo(QStringLiteral("Selection Display"), {"Marching Ants", "Overlay", "Greyscale", "Spectrum"}, bottom);
  display->setToolTip(QStringLiteral("How the selection shows: Overlay, Greyscale and Spectrum show feathered (partial) selection"));
  connect(display, &QComboBox::currentIndexChanged, this, [this](int index) {
    auto options = canvas_->pixel_selection_options(); options.display = static_cast<vecto::core::PixelSelectionDisplay>(index);
    canvas_->set_pixel_selection_options(options);
  });
  auto* quick_mask = new QPushButton(QStringLiteral("Quick Mask"), content);
  quick_mask->setObjectName(QStringLiteral("PixelSelectionQuickMask"));
  quick_mask->setCheckable(true);
  quick_mask->setToolTip(QStringLiteral("Quick Mask (Q) · paint the selection with the Paint Brush over a red overlay: white selects, black deselects"));
  bottom->addWidget(quick_mask);
  connect(quick_mask, &QPushButton::clicked, this, [this](bool checked) { canvas_->set_quick_mask(checked); refresh_values_(); });
  auto* target = combo(QStringLiteral("Transform Target"), {"Selection Boundary", "Selected Pixels", "Duplicate Pixels"}, bottom);
  const auto button = [&](const QString& label, const QString& name, auto action) {
    auto* control = new QPushButton(label, content); control->setObjectName(name);
    bottom->addWidget(control); connect(control, &QPushButton::clicked, this, action); return control;
  };
  auto* transform = button(QStringLiteral("Transform"), QStringLiteral("PixelSelectionTransform"), [this, target] {
    canvas_->begin_pixel_transform(target->currentIndex() != 0, target->currentIndex() == 2);
  });
  transform->setToolTip(QStringLiteral("Ctrl+T: pixels · Ctrl+Shift+T: boundary · Ctrl-drag: move pixels · Ctrl+Alt-drag: duplicate"));
  auto* content_fill = button(QStringLiteral("Content-Aware Fill…"), QStringLiteral("PixelSelectionContentFill"), [this] {
    auto* anchor = findChild<QPushButton*>(QStringLiteral("PixelSelectionContentFill"));
    if (!anchor) return;
    show_content_fill_popup(*anchor, canvas_->content_fill_options(), [this](const vecto::core::ContentFillOptions& options) {
      canvas_->content_aware_fill(options);
      refresh_values_();
    });
  });
  content_fill->setToolTip(QStringLiteral("Fill the selected pixels with content from their surroundings"));
  auto* resampling = combo(QStringLiteral("Pixel Resampling"), {"Nearest", "Bilinear", "Bicubic", "Catmull-Rom", "Lanczos"}, bottom);
  connect(resampling, &QComboBox::currentIndexChanged, this, [this](int index) {
    auto options = canvas_->pixel_selection_options(); options.resampling = static_cast<vecto::core::PaintResampling>(index);
    canvas_->set_pixel_selection_options(options);
  });
  // Refine Edge runs inline: the section replaces the selection controls while it runs.
  auto* refine = button(QStringLiteral("Refine Edge"), QStringLiteral("PixelSelectionRefineEdge"), [this] {
    canvas_->begin_refine_edge();
    refresh_values_();
  });
  bind_attribute_help(refine, QStringLiteral("PixelSelectionRefineEdge"));
  auto* apply = button(QStringLiteral("Apply"), QStringLiteral("PixelSelectionApply"), [this] { canvas_->finish_pixel_edit(true); });
  auto* cancel = button(QStringLiteral("Cancel"), QStringLiteral("PixelSelectionCancel"), [this] { canvas_->finish_pixel_edit(false); });
  // Everything above hides while Refine Edge runs, except the brush Diameter and Display.
  std::vector<QWidget*> selection_controls;
  for (int index = 0; index < top->count(); ++index)
    if (auto* widget = top->itemAt(index)->widget(); widget && widget != diameter && widget != display)
      selection_controls.push_back(widget);
  auto* refine_section = new PixelRefineSection(*canvas_, content);
  top->addWidget(refine_section);
  bottom->addStretch();
  refresh_values_ = [this, shape, mode_group, combine, tolerance, falloff, range, sample, diameter, feather, edge_width, frequency,
                     antialias, contiguous,
                     install_ai, transform, content_fill, apply, cancel, resampling, display, quick_mask, refine,
                     refine_section, selection_controls, mesh_actions] {
    const auto& options = canvas_->pixel_selection_options();
    const bool refining = canvas_->refine_edge_active();
    refine_section->setVisible(refining);
    refine_section->refresh();
    for (auto* widget : selection_controls) widget->setVisible(!refining);
    const QSignalBlocker b2(combine), b3(tolerance), b4(diameter), b5(feather), b6(antialias), b7(contiguous), b8(resampling), b9(display);
    const QSignalBlocker b10(edge_width), b11(frequency), b12(falloff), b13(range), b14(sample);
    range->setCurrentIndex(static_cast<int>(options.color_range));
    sample->setCurrentIndex(static_cast<int>(options.sample));
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(falloff, editor_)) falloff->setValue(options.falloff * 100);
    display->setCurrentIndex(static_cast<int>(options.display));
    quick_mask->setChecked(canvas_->quick_mask_active());
    if (auto* mode = shape->button(static_cast<int>(options.shape))) mode->setChecked(true);
    combine->setCurrentIndex(static_cast<int>(options.combine));
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(tolerance, editor_)) tolerance->setValue(options.tolerance*100);
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(diameter, editor_)) diameter->setValue(options.diameter);
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(feather, editor_)) feather->setValue(options.feather);
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(edge_width, editor_)) edge_width->setValue(options.edge_width);
    if (!vecto::ui::windows::InspectorRefresh::preserve_pending_input(frequency, editor_)) frequency->setValue(options.frequency);
    antialias->setChecked(options.antialias); contiguous->setChecked(options.contiguous);
    using vecto::core::PixelSelectionShape;
    const bool color = options.shape == PixelSelectionShape::color, paint = options.shape == PixelSelectionShape::paint;
    const bool magnetic = options.shape == PixelSelectionShape::magnetic;
    // While refining, Diameter sizes the Refine Edge brush.
    diameter->setVisible(paint || refining);
    if (!refining) {
      const bool sampled = options.color_range == vecto::core::PixelColorRange::sampled;
      tolerance->setVisible(color); falloff->setVisible(color); range->setVisible(color);
      contiguous->setVisible(color && sampled);
      sample->setVisible(color || paint || magnetic || options.shape == PixelSelectionShape::object);
      edge_width->setVisible(magnetic); frequency->setVisible(magnetic);
      install_ai->setVisible(options.shape == PixelSelectionShape::object && !matte_segmentation_model_available());
    }
    const bool active = canvas_->pixel_transform_active();
    const auto selected = editor_.paint_layers.pixel_selection_target();
    transform->setEnabled(!active && selected && editor_.paint_layers.pixel_selection_for(*selected));
    content_fill->setEnabled(!active && !canvas_->content_fill_running() && selected && editor_.paint_layers.pixel_selection_for(*selected));
    refine->setEnabled(!active && ((selected && editor_.paint_layers.pixel_selection_for(*selected)) ||
                                   canvas_->object_selection_pending()));
    apply->setEnabled(active); cancel->setEnabled(active); mode_group->setEnabled(!active); combine->setEnabled(!active);
    resampling->setCurrentIndex(static_cast<int>(options.resampling)); resampling->setEnabled(!active);

    // Points of a selected Gaussian Splat: the four drawn shapes, Combination and the Mesh actions.
    const bool points = !refining && !active && canvas_->pixel_selection_tool_active() &&
                        SplatMeshActions::target(editor_).has_value();
    for (int index = static_cast<int>(PixelSelectionShape::color); index < shape->buttons().size(); ++index) {
      shape->button(index)->setVisible(!points);
    }
    mesh_actions->setVisible(points);
    if (points) {
      for (auto* widget : selection_controls) {
        if (widget != mode_group && widget != combine && widget != mesh_actions) widget->setVisible(false);
      }
      diameter->setVisible(false);
      display->setVisible(false);
      if (auto* mode = shape->button(static_cast<int>(splat_point_shape(options.shape)))) mode->setChecked(true);
      mesh_actions->refresh();
    }
  };
  refresh_values_();
  hide();
}

}  // namespace vecto_desktop
