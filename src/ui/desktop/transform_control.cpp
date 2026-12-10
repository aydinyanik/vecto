#include "transform_control.hpp"
#include "../windows/attribute_help.hpp"

#include "../windows/alignment_preview_button.hpp"
#include "../windows/menu_button.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/alignment_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "../windows/product_dialog.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QStyle>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <array>

namespace vecto_desktop {

using namespace vecto::ui::windows;

namespace {

const std::array<QString, 4>& transform_labels() {
  static const std::array<QString, 4> names{
      QStringLiteral("Mirror Horizontally"), QStringLiteral("Mirror Vertically"),
      QStringLiteral("Rotate Clockwise 90 Degrees"),
      QStringLiteral("Rotate Counterclockwise 90 Degrees")};
  return names;
}

}  // namespace

TransformControl::TransformControl(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()), canvas_(&shell.canvas()) {
  setObjectName(QStringLiteral("TransformControl"));
  transform_button_ = new QToolButton(this);
  transform_button_->setObjectName(QStringLiteral("TransformButton"));
  vecto::ui::windows::bind_attribute_help(transform_button_, QStringLiteral("TransformButton"), {}, QStringLiteral("Transform"));
  transform_button_->setText(QStringLiteral("Transform"));
  transform_button_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  transform_button_->setAccessibleName(QStringLiteral("Mirror and rotate selection"));
  transform_menu_button_ = new QToolButton(this);
  transform_menu_button_->setObjectName(QStringLiteral("TransformMenuButton"));
  vecto::ui::windows::bind_attribute_help(transform_menu_button_, QStringLiteral("TransformMenuButton"), {}, QStringLiteral("Transform"));
  transform_menu_button_->setIcon(vecto::ui::windows::ui_icon(
      u"chevron-down", {14, 14}, QByteArrayLiteral("#D9DBD4"), devicePixelRatioF()));
  transform_menu_button_->setIconSize({14, 14});
  transform_menu_button_->setAccessibleName(QStringLiteral("Open transform menu"));

  transform_menu_ = new QMenu(this);
  transform_menu_->setObjectName(QStringLiteral("TransformMenu"));
  transform_menu_->setAccessibleName(QStringLiteral("Mirror and rotate selection"));
  auto* transform_action = new QWidgetAction(transform_menu_);
  auto* transform_panel = new QWidget(transform_menu_);
  transform_panel->setObjectName(QStringLiteral("TransformPanel"));
  transform_panel->setMinimumWidth(300);
  auto* transform_panel_layout = new QVBoxLayout(transform_panel);
  transform_panel_layout->setContentsMargins(12, 12, 12, 12);
  transform_panel_layout->setSpacing(10);

  const auto add_transform_label = [transform_panel, transform_panel_layout](
                                       const QString& text) {
    auto* label = new QLabel(text, transform_panel);
    label->setObjectName(QStringLiteral("TransformSectionLabel"));
    transform_panel_layout->addWidget(label);
  };
  const auto add_transform_separator = [transform_panel, transform_panel_layout] {
    auto* separator = new QFrame(transform_panel);
    separator->setObjectName(QStringLiteral("TransformSeparator"));
    separator->setFixedHeight(1);
    transform_panel_layout->addWidget(separator);
  };
  const auto add_transform_grid = [transform_panel, transform_panel_layout] {
    auto* holder = new QWidget(transform_panel);
    holder->setObjectName(QStringLiteral("TransformButtonGrid"));
    auto* grid = new QGridLayout(holder);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    transform_panel_layout->addWidget(holder);
    return grid;
  };
  const auto make_transform_button = [transform_panel](const QString& text,
                                                        const QString& accessible_name) {
    auto* button = new AlignmentPreviewButton(text, transform_panel);
    button->setMinimumSize(130, 38);
    button->setAccessibleName(accessible_name);
    return button;
  };

  add_transform_label(QStringLiteral("MIRROR"));
  auto* mirror_grid = add_transform_grid();
  transform_buttons_[0] = make_transform_button(
      QStringLiteral("Horizontal"), QStringLiteral("Mirror selection horizontally"));
  transform_buttons_[1] = make_transform_button(
      QStringLiteral("Vertical"), QStringLiteral("Mirror selection vertically"));
  mirror_grid->addWidget(transform_buttons_[0], 0, 0);
  mirror_grid->addWidget(transform_buttons_[1], 0, 1);

  add_transform_separator();
  add_transform_label(QStringLiteral("ROTATE 90°"));
  auto* rotation_grid = add_transform_grid();
  transform_buttons_[2] = make_transform_button(
      QStringLiteral("Clockwise"), QStringLiteral("Rotate selection 90 degrees clockwise"));
  transform_buttons_[3] = make_transform_button(
      QStringLiteral("Counterclockwise"),
      QStringLiteral("Rotate selection 90 degrees counterclockwise"));
  rotation_grid->addWidget(transform_buttons_[2], 0, 0);
  rotation_grid->addWidget(transform_buttons_[3], 0, 1);

  // 3D Spline commands (docs/features/splines-3d.md). Each shows only while the
  // selection has something it applies to; sync() hides the section otherwise.
  spline_separator_ = new QFrame(transform_panel);
  spline_separator_->setObjectName(QStringLiteral("TransformSeparator"));
  spline_separator_->setFixedHeight(1);
  transform_panel_layout->addWidget(spline_separator_);
  spline_label_ = new QLabel(QStringLiteral("3D SPLINE"), transform_panel);
  spline_label_->setObjectName(QStringLiteral("TransformSectionLabel"));
  transform_panel_layout->addWidget(spline_label_);
  auto* spline_grid = add_transform_grid();
  // The buttons keep the shared AlignmentPreviewButton object name, which themes them.
  convert_spline_button_ = make_transform_button(
      QStringLiteral("Convert to 3D Spline"), QStringLiteral("Convert selection to 3D Splines"));
  flatten_spline_button_ = make_transform_button(
      QStringLiteral("Flatten to Path"), QStringLiteral("Flatten selected 3D Splines to Paths"));
  vecto::ui::windows::bind_attribute_help(convert_spline_button_, QStringLiteral("ConvertToSpline3DButton"), {},
                                          QStringLiteral("Convert to 3D Spline"));
  vecto::ui::windows::bind_attribute_help(flatten_spline_button_, QStringLiteral("FlattenSpline3DButton"), {},
                                          QStringLiteral("Flatten to Path"));
  spline_grid->addWidget(convert_spline_button_, 0, 0);
  spline_grid->addWidget(flatten_spline_button_, 0, 1);
  connect(convert_spline_button_, &QPushButton::clicked, this, [this] {
    transform_menu_->close();
    const auto result = editor_.paths.convert_selection_to_spline_3d();
    show_status(QString::fromStdString(result.message));
    canvas_->submit_scene();
    canvas_->update_overlays();
    sync_panels();
  });
  connect(flatten_spline_button_, &QPushButton::clicked, this, [this] {
    transform_menu_->close();
    // Points off the plane and Z keys do not survive: ask before dropping them.
    const bool discards = editor_.paths.selection_flatten_discards_depth();
    if (discards && !vecto::ui::windows::confirm_action(
            window(), QStringLiteral("Flatten to Path"),
            QStringLiteral("Some points are off the spline's plane or have Z keys. "
                           "Flattening moves them onto the plane along local Z and removes the Z keys."),
            QStringLiteral("Flatten"), vecto::ui::windows::ProductDialog::ButtonRole::primary,
            QStringLiteral("FlattenSpline3DConfirm")))
      return;
    const auto result = editor_.paths.flatten_selection_to_paths(discards);
    show_status(QString::fromStdString(result.message));
    canvas_->submit_scene();
    canvas_->update_overlays();
    sync_panels();
  });

  transform_action->setDefaultWidget(transform_panel);
  transform_menu_->addAction(transform_action);

  const auto cancel_transform_preview = [this] {
    if (!transform_preview_button_) return;
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    transform_preview_button_ = nullptr;
    canvas_->submit_scene();
    canvas_->update_overlays();
  };
  const auto configure_transform_preview = [this, cancel_transform_preview](
      AlignmentPreviewButton* button, QString label,
      vecto::core::SelectionTransformOperation operation) {
    const auto preview = [this, button, label, operation, cancel_transform_preview] {
      if (transform_preview_button_ == button) return;
      cancel_transform_preview();
      auto result = editor_.session.begin_transaction(label.toStdString());
      if (result.ok) result = editor_.alignment.stream_selection_transform(operation);
      if (!result.ok) {
        if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
        show_status(QStringLiteral("Transform unavailable · ") +
                           QString::fromStdString(result.message));
        return;
      }
      transform_preview_button_ = button;
      canvas_->submit_scene();
      canvas_->update_overlays();
    };
    button->setPreviewCallbacks(preview, [this, button, cancel_transform_preview] {
      if (transform_preview_button_ == button) cancel_transform_preview();
    });
    connect(button, &QPushButton::clicked, this,
            [this, button, preview] {
      if (transform_preview_button_ != button) preview();
      if (transform_preview_button_ != button || !editor_.session.transaction_active()) return;
      const auto result = editor_.session.commit_transaction();
      transform_preview_button_ = nullptr;
      if (!result.ok)
        show_status(QStringLiteral("Transform unavailable · ") +
                         QString::fromStdString(result.message));
      transform_menu_->close();
      sync_panels();
    });
  };
  const std::array<vecto::core::SelectionTransformOperation, 4> transform_operations{
      vecto::core::SelectionTransformOperation::mirror_horizontal,
      vecto::core::SelectionTransformOperation::mirror_vertical,
      vecto::core::SelectionTransformOperation::rotate_clockwise_90,
      vecto::core::SelectionTransformOperation::rotate_counterclockwise_90};
  for (std::size_t index = 0; index < transform_buttons_.size(); ++index)
    configure_transform_preview(transform_buttons_[index], transform_labels()[index],
                                transform_operations[index]);

  const auto set_transform_menu_active = [this](bool active) {
    setProperty("menuOpen", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
    if (!active) {
      transform_button_->setDown(false);
      transform_menu_button_->setDown(false);
      transform_button_->clearFocus();
      transform_menu_button_->clearFocus();
    }
  };
  connect(transform_menu_, &QMenu::aboutToHide, this,
          [this, cancel_transform_preview, set_transform_menu_active] {
    cancel_transform_preview();
    set_transform_menu_active(false);
    QTimer::singleShot(0, this, [this, set_transform_menu_active] {
      if (!transform_menu_->isVisible()) set_transform_menu_active(false);
    });
  });
  connect(transform_menu_, &QMenu::aboutToShow, this, [this] {
    QTimer::singleShot(0, transform_menu_, [this] {
      const QSize menu_size = transform_menu_->width() > 0 ? transform_menu_->size() : transform_menu_->sizeHint();
      transform_menu_->move(right_aligned_popup_position(*this, menu_size));
    });
  });
  const auto show_transform_menu = [this, set_transform_menu_active] {
    const QSize hint = transform_menu_->sizeHint();
    const QPoint position = right_aligned_popup_position(*this, {std::max(hint.width(), 300), hint.height()});
    set_transform_menu_active(true);
    transform_menu_->popup(position);
  };
  connect(transform_button_, &QToolButton::clicked, this, show_transform_menu);
  connect(transform_menu_button_, &QToolButton::clicked, this, show_transform_menu);
  vecto::ui::windows::fit_split_dropdown(*this, *transform_button_, *transform_menu_button_);
}

std::array<PreviewCommand, 4> TransformControl::menu_commands() const {
  std::array<PreviewCommand, 4> commands;
  for (std::size_t index = 0; index < commands.size(); ++index)
    commands[index] = {transform_labels()[index], transform_buttons_[index]};
  return commands;
}

void TransformControl::sync(std::size_t selected_roots) {
  setEnabled(selected_roots != 0);
  for (auto* button : transform_buttons_)
    if (button) button->setEnabled(selected_roots != 0);
  // Convert shows for curves and shapes that have 3D on; Flatten for 3D Splines.
  const bool convertible = selected_roots != 0 && editor_.paths.selection_convertible_to_spline_3d();
  const bool flattenable = selected_roots != 0 && editor_.paths.selection_has_spline_3d();
  convert_spline_button_->setVisible(convertible);
  flatten_spline_button_->setVisible(flattenable);
  spline_separator_->setVisible(convertible || flattenable);
  spline_label_->setVisible(convertible || flattenable);
}

void TransformControl::sync_panels() { shell_.sync_panels({}); }

}  // namespace vecto_desktop
