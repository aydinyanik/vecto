#include "alignment_control.hpp"
#include "../windows/attribute_help.hpp"

#include "../windows/alignment_preview_button.hpp"
#include "../windows/menu_button.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/alignment_commands.hpp"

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

const std::array<QString, 6>& align_names() {
  static const std::array<QString, 6> names{
      QStringLiteral("Left"), QStringLiteral("Center"), QStringLiteral("Right"),
      QStringLiteral("Top"), QStringLiteral("Middle"), QStringLiteral("Bottom")};
  return names;
}

const std::array<QString, 4>& distribution_names() {
  static const std::array<QString, 4> names{
      QStringLiteral("Centers H"), QStringLiteral("Centers V"),
      QStringLiteral("Gaps H"), QStringLiteral("Gaps V")};
  return names;
}

}  // namespace


AlignmentControl::AlignmentControl(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()), canvas_(&shell.canvas()) {
  setObjectName(QStringLiteral("AlignmentControl"));
  alignment_button_ = new QToolButton(this);
  alignment_button_->setObjectName(QStringLiteral("AlignmentButton"));
  vecto::ui::windows::bind_attribute_help(alignment_button_, QStringLiteral("AlignmentButton"), {}, QStringLiteral("Align"));
  alignment_button_->setText(QStringLiteral("Align"));
  alignment_button_->setToolButtonStyle(Qt::ToolButtonTextOnly);
  alignment_button_->setAccessibleName(QStringLiteral("Alignment and distribution"));
  alignment_menu_button_ = new QToolButton(this);
  alignment_menu_button_->setObjectName(QStringLiteral("AlignmentMenuButton"));
  vecto::ui::windows::bind_attribute_help(alignment_menu_button_, QStringLiteral("AlignmentMenuButton"), {}, QStringLiteral("Align"));
  alignment_menu_button_->setIcon(vecto::ui::windows::ui_icon(
      u"chevron-down", {14, 14}, QByteArrayLiteral("#D9DBD4"), devicePixelRatioF()));
  alignment_menu_button_->setIconSize({14, 14});
  alignment_menu_button_->setAccessibleName(QStringLiteral("Open alignment menu"));

  alignment_menu_ = new QMenu(this);
  alignment_menu_->setObjectName(QStringLiteral("AlignmentMenu"));
  alignment_menu_->setAccessibleName(QStringLiteral("Alignment and distribution"));
  auto* alignment_action = new QWidgetAction(alignment_menu_);
  auto* panel = new QWidget(alignment_menu_);
  panel->setObjectName(QStringLiteral("AlignmentPanel"));
  panel->setMinimumWidth(372);
  auto* panel_layout = new QVBoxLayout(panel);
  panel_layout->setContentsMargins(12, 12, 12, 12);
  panel_layout->setSpacing(10);

  const auto add_section_label = [panel, panel_layout](const QString& text) {
    auto* label = new QLabel(text, panel);
    label->setObjectName(QStringLiteral("AlignmentSectionLabel"));
    panel_layout->addWidget(label);
  };
  const auto add_separator = [panel, panel_layout] {
    auto* separator = new QFrame(panel);
    separator->setObjectName(QStringLiteral("AlignmentSeparator"));
    separator->setFixedHeight(1);
    panel_layout->addWidget(separator);
  };
  const auto add_grid = [panel, panel_layout] {
    auto* holder = new QWidget(panel);
    holder->setObjectName(QStringLiteral("AlignmentButtonGrid"));
    auto* grid = new QGridLayout(holder);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    panel_layout->addWidget(holder);
    return grid;
  };
  const auto make_button = [panel](const QString& text) {
    auto* button = new AlignmentPreviewButton(text, panel);
    button->setMinimumSize(108, 38);
    return button;
  };

  add_section_label(QStringLiteral("ALIGN TO SELECTION"));
  auto* selection_grid = add_grid();
  const std::array<vecto::core::AlignmentEdge, 6> align_edges{
      vecto::core::AlignmentEdge::left,
      vecto::core::AlignmentEdge::horizontal_center,
      vecto::core::AlignmentEdge::right,
      vecto::core::AlignmentEdge::top,
      vecto::core::AlignmentEdge::vertical_center,
      vecto::core::AlignmentEdge::bottom};
  for (std::size_t index = 0; index < align_selection_buttons_.size(); ++index) {
    align_selection_buttons_[index] = make_button(align_names()[index]);
    selection_grid->addWidget(align_selection_buttons_[index],
                              static_cast<int>(index / 3), static_cast<int>(index % 3));
  }

  add_separator();
  add_section_label(QStringLiteral("ALIGN TO ARTBOARD"));
  auto* artboard_grid = add_grid();
  for (std::size_t index = 0; index < align_artboard_buttons_.size(); ++index) {
    align_artboard_buttons_[index] = make_button(align_names()[index]);
    artboard_grid->addWidget(align_artboard_buttons_[index],
                            static_cast<int>(index / 3), static_cast<int>(index % 3));
  }

  add_separator();
  add_section_label(QStringLiteral("DISTRIBUTE"));
  auto* distribution_grid = add_grid();
  const std::array<vecto::core::DistributionKind, 4> distribution_kinds{
      vecto::core::DistributionKind::horizontal_centers,
      vecto::core::DistributionKind::vertical_centers,
      vecto::core::DistributionKind::horizontal_gaps,
      vecto::core::DistributionKind::vertical_gaps};
  for (std::size_t index = 0; index < distribute_buttons_.size(); ++index) {
    distribute_buttons_[index] = make_button(distribution_names()[index]);
    distribution_grid->addWidget(distribute_buttons_[index],
                                 static_cast<int>(index / 2), static_cast<int>(index % 2));
  }
  add_separator();
  reset_coordinates_button_ = make_button(QStringLiteral("Reset Coordinates"));
  reset_coordinates_button_->setObjectName(QStringLiteral("ResetCoordinates"));
  reset_coordinates_button_->setToolTip(QStringLiteral(
      "Reset selected objects' position, rotation and origin to zero, and scale to one"));
  panel_layout->addWidget(reset_coordinates_button_);
  alignment_action->setDefaultWidget(panel);
  alignment_menu_->addAction(alignment_action);

  const auto cancel_alignment_preview = [this] {
    if (!alignment_preview_button_) return;
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    alignment_preview_button_ = nullptr;
    canvas_->submit_scene();
    canvas_->update_overlays();
  };
  const auto configure_preview = [this, cancel_alignment_preview](
      AlignmentPreviewButton* button, QString label,
      std::function<vecto::core::ActionResult()> operation) {
    const auto preview = [this, button, label, operation, cancel_alignment_preview] {
      if (alignment_preview_button_ == button) return;
      cancel_alignment_preview();
      auto result = editor_.session.begin_transaction(label.toStdString());
      if (result.ok) result = operation();
      if (!result.ok) {
        if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
        show_status(QStringLiteral("Alignment unavailable · ") +
                           QString::fromStdString(result.message));
        return;
      }
      alignment_preview_button_ = button;
      canvas_->submit_scene();
      canvas_->update_overlays();
    };
    button->setPreviewCallbacks(preview, [this, button, cancel_alignment_preview] {
      if (alignment_preview_button_ == button) cancel_alignment_preview();
    });
    connect(button, &QPushButton::clicked, this,
            [this, button, preview, cancel_alignment_preview] {
      if (alignment_preview_button_ != button) preview();
      if (alignment_preview_button_ != button || !editor_.session.transaction_active()) return;
      const auto result = editor_.session.commit_transaction();
      alignment_preview_button_ = nullptr;
      if (!result.ok)
        show_status(QStringLiteral("Alignment unavailable · ") +
                         QString::fromStdString(result.message));
      alignment_menu_->close();
      sync_panels();
    });
  };
  for (std::size_t index = 0; index < align_edges.size(); ++index) {
    configure_preview(align_selection_buttons_[index],
                      QStringLiteral("Align Selection"),
                      [this, edge = align_edges[index]] {
      return editor_.alignment.stream_alignment(edge, vecto::core::AlignmentReference::selection);
    });
    configure_preview(align_artboard_buttons_[index],
                      QStringLiteral("Align to Artboard"),
                      [this, edge = align_edges[index]] {
      return editor_.alignment.stream_alignment(edge, vecto::core::AlignmentReference::active_artboard);
    });
  }
  for (std::size_t index = 0; index < distribution_kinds.size(); ++index) {
    configure_preview(distribute_buttons_[index],
                      QStringLiteral("Distribute Selection"),
                      [this, kind = distribution_kinds[index]] {
      return editor_.alignment.stream_distribution(kind);
    });
  }
  configure_preview(reset_coordinates_button_, QStringLiteral("Reset Coordinates"), [this] {
    static constexpr std::string_view prefixes[]{"transform."};
    const vecto::core::TransformIntent defaults;
    std::vector<vecto::core::PropertyEdit> edits;
    const auto& document = editor_.session.document();
    const bool scale_available = std::ranges::any_of(editor_.session.selection().ordered,
        [&](const auto& id) { return document.transform_of(id) && !vecto::core::camera_of(document, id); });
    for (const auto channel : vecto::core::kTransformPrefixChannels) {
      if (!scale_available && channel.starts_with("scale.")) continue;
      edits.push_back({std::string(prefixes[0]) + std::string(channel),
                       *vecto::core::transform_prefix_channel(defaults, channel)});
    }
    for (const auto& property : editor_.properties.common_properties({}, prefixes)) {
      auto value = vecto::core::transform_prefix_default(property.id);
      if (const auto* spec = vecto::core::spatial_number(property.id)) value = spec->initial;
      if (value) edits.push_back({property.id, *value});
    }
    return editor_.properties.stream_properties(edits);
  });
  const auto set_alignment_menu_active = [this](bool active) {
    setProperty("menuOpen", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
    if (!active) {
      alignment_button_->setDown(false);
      alignment_menu_button_->setDown(false);
      alignment_button_->clearFocus();
      alignment_menu_button_->clearFocus();
    }
  };
  connect(alignment_menu_, &QMenu::aboutToHide, this,
          [this, cancel_alignment_preview, set_alignment_menu_active] {
    cancel_alignment_preview();
    set_alignment_menu_active(false);
    // Popup dismissal can complete inside the originating mouse dispatch.
    // Clear transient pressed/focus state again after that dispatch finishes.
    QTimer::singleShot(0, this, [this, set_alignment_menu_active] {
      if (!alignment_menu_->isVisible()) set_alignment_menu_active(false);
    });
  });
  connect(alignment_menu_, &QMenu::aboutToShow, this, [this] {
    QTimer::singleShot(0, alignment_menu_, [this] {
      const QSize menu_size = alignment_menu_->width() > 0 ? alignment_menu_->size() : alignment_menu_->sizeHint();
      alignment_menu_->move(right_aligned_popup_position(*this, menu_size));
    });
  });
  const auto show_alignment_menu = [this, set_alignment_menu_active] {
    const QSize hint = alignment_menu_->sizeHint();
    const QPoint position = right_aligned_popup_position(*this, {std::max(hint.width(), 372), hint.height()});
    set_alignment_menu_active(true);
    alignment_menu_->popup(position);
  };
  connect(alignment_button_, &QToolButton::clicked, this, show_alignment_menu);
  connect(alignment_menu_button_, &QToolButton::clicked, this, show_alignment_menu);
  vecto::ui::windows::fit_split_dropdown(*this, *alignment_button_, *alignment_menu_button_);
}

std::array<PreviewCommand, 6> AlignmentControl::selection_commands() const {
  std::array<PreviewCommand, 6> commands;
  for (std::size_t index = 0; index < commands.size(); ++index)
    commands[index] = {align_names()[index], align_selection_buttons_[index]};
  return commands;
}

std::array<PreviewCommand, 6> AlignmentControl::artboard_commands() const {
  std::array<PreviewCommand, 6> commands;
  for (std::size_t index = 0; index < commands.size(); ++index)
    commands[index] = {align_names()[index], align_artboard_buttons_[index]};
  return commands;
}

std::array<PreviewCommand, 4> AlignmentControl::distribute_commands() const {
  std::array<PreviewCommand, 4> commands;
  for (std::size_t index = 0; index < commands.size(); ++index)
    commands[index] = {distribution_names()[index], distribute_buttons_[index]};
  return commands;
}

void AlignmentControl::sync(std::size_t selected_roots) {
  setEnabled(selected_roots != 0);
  for (auto* button : align_selection_buttons_)
    if (button) button->setEnabled(selected_roots >= 2);
  for (auto* button : align_artboard_buttons_)
    if (button) button->setEnabled(selected_roots != 0);
  for (auto* button : distribute_buttons_)
    if (button) button->setEnabled(selected_roots >= 3);
}

void AlignmentControl::sync_panels() { shell_.sync_panels({}); }

}  // namespace vecto_desktop
