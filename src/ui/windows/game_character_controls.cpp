#include "game_character_controls.hpp"

#include "attribute_help.hpp"
#include "collapsible_attribute_section.hpp"
#include "game_character_skins_controls.hpp"  // GAME-032
#include "mixed_value_widgets.hpp"  // GAME-044
#include "../numeric_field_factory.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <cmath>

namespace vecto::ui::windows {

GameCharacterControls::GameCharacterControls(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("gameCharacterControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  // GAME-046: the shared folding header, open by default; the Attributes panel remembers the fold.
  auto* body = new QWidget(this);
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(0, 0, 0, 0);
  auto* section = new CollapsibleAttributeSection(QStringLiteral("Game Export"), body, this);
  bind_attribute_help(section->findChild<QToolButton*>(QStringLiteral("attributeSectionHeader")),
                      QStringLiteral("game_character.section"));
  outer->addWidget(section);
  auto* rows = new QFormLayout;
  rows->setContentsMargins(4, 0, 4, 4);
  rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  layout->addLayout(rows);

  name_ = new QLineEdit(this);
  name_->setObjectName(QStringLiteral("game_character.output_name"));
  name_->setAccessibleName(QStringLiteral("Output Name"));
  name_->setMaxLength(int(core::kGameCharacterMaximumNameBytes));
  bind_attribute_help(name_, QStringLiteral("game_character.output_name"));
  rows->addRow(QStringLiteral("Output Name"), name_);
  connect(name_, &QLineEdit::editingFinished, this, [this] {
    if (refreshing_) return;
    const auto text = name_->text().trimmed().toStdString();
    edit([text](core::GameCharacterIntent& settings) { settings.output_name = text; });
  });
  // GAME-046: Deformation and Tolerance (GAME-013), the saved settings the bridge also edits.
  deformation_ = new QComboBox(this);
  deformation_->setObjectName(QStringLiteral("game_character.deformation"));
  deformation_->setAccessibleName(QStringLiteral("Deformation"));
  deformation_->addItem(QStringLiteral("Live Mesh"), int(core::GameCharacterDeformation::live_mesh));
  deformation_->addItem(QStringLiteral("Corrections"), int(core::GameCharacterDeformation::corrections));
  deformation_->addItem(QStringLiteral("Both"), int(core::GameCharacterDeformation::both));
  bind_attribute_help(deformation_, QStringLiteral("game_character.deformation"));
  rows->addRow(QStringLiteral("Deformation"), deformation_);
  connect(deformation_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto mode = static_cast<core::GameCharacterDeformation>(deformation_->itemData(index).toInt());
    edit([mode](core::GameCharacterIntent& settings) { settings.deformation = mode; });
  });
  // A distance in document units, shown in the artboard's length unit.
  auto* tolerance_row = ui::make_numeric_field(QStringLiteral("Tolerance"), core::kGameCharacterDefaultTolerance, {
      .object_name = QStringLiteral("game_character.tolerance"),
      .minimum = core::kGameCharacterMinimumTolerance, .maximum = core::kGameCharacterMaximumTolerance,
      .decimals = 2, .step = 0.01, .keyboard_tracking = false}, this);
  tolerance_ = tolerance_row->editor();
  bind_attribute_help(tolerance_, QStringLiteral("game_character.tolerance"));
  rows->addRow(QString(), tolerance_row);
  connect(tolerance_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (refreshing_) return;
    const double tolerance = tolerance_->value();
    edit([tolerance](core::GameCharacterIntent& settings) { settings.tolerance = tolerance; });
  });

  // GAME-046: the ATLAS group, folded by default, holds the atlas rows.
  auto* atlas_body = new QWidget(body);
  auto* atlas_rows = new QFormLayout(atlas_body);
  atlas_rows->setContentsMargins(4, 0, 4, 4);
  atlas_rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  auto* atlas = new CollapsibleAttributeSection(QStringLiteral("Atlas"), atlas_body, body);
  atlas->setDefaultExpanded(false);
  bind_attribute_help(atlas->findChild<QToolButton*>(QStringLiteral("attributeSectionHeader")),
                      QStringLiteral("game_character.atlas"));
  layout->addWidget(atlas);
  rows = atlas_rows;  // Atlas Scale and Padding, unchanged, now inside ATLAS
  // Atlas Scale shows percent (100 % = one atlas pixel per document unit), the shared % policy.
  auto* scale_row = ui::make_numeric_field(QStringLiteral("Atlas Scale"), 100, {
      .object_name = QStringLiteral("game_character.atlas_scale"),
      .minimum = core::kGameCharacterMinimumScale * 100, .maximum = core::kGameCharacterMaximumScale * 100,
      .decimals = 0, .step = 1, .keyboard_tracking = false, .suffix = QStringLiteral(" %")}, this);
  scale_ = scale_row->editor();
  bind_attribute_help(scale_, QStringLiteral("game_character.atlas_scale"));
  rows->addRow(QString(), scale_row);
  auto* padding_row = ui::make_numeric_field(QStringLiteral("Padding"), 2, {
      .object_name = QStringLiteral("game_character.padding"), .minimum = 0,
      .maximum = core::kGameCharacterMaximumPadding, .decimals = 0, .step = 1, .keyboard_tracking = false,
      .suffix = QStringLiteral(" px")}, this);
  padding_ = padding_row->editor();
  bind_attribute_help(padding_, QStringLiteral("game_character.padding"));
  rows->addRow(QString(), padding_row);
  // GAME-044: Sizes, Page Size, Alpha and Shared Atlas, under Padding (approved mock-up).
  {
    auto* sizes_row = new QWidget(atlas_body);
    auto* sizes_layout = new QHBoxLayout(sizes_row);
    sizes_layout->setContentsMargins(0, 0, 0, 0);
    sizes_layout->setSpacing(16);
    const std::array<std::pair<const char*, std::uint8_t>, 3> sizes{
        {{"0.5×", core::kGameCharacterSizeHalf},
         {"1×", core::kGameCharacterSizeOne},
         {"2×", core::kGameCharacterSizeDouble}}};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
      auto* box = new MixedStateCheckBox(QString::fromUtf8(sizes[i].first), sizes_row);
      box->setObjectName(QStringLiteral("game_character.sizes.%1").arg(i));
      box->setAccessibleName(QStringLiteral("Sizes ") + box->text());
      bind_attribute_help(box, QStringLiteral("game_character.sizes"));
      sizes_layout->addWidget(box);
      sizes_[i] = box;
      const auto bit = sizes[i].second;
      connect(box, &QCheckBox::clicked, this, [this, bit](bool on) {
        if (refreshing_) return;
        edit([bit, on](core::GameCharacterIntent& settings) {
          const auto next = static_cast<std::uint8_t>(on ? settings.sizes | bit : settings.sizes & ~bit);
          if (next != 0) settings.sizes = next;  // at least one Size stays on
        });
        QTimer::singleShot(0, this, [this] { refresh(); });
      });
    }
    sizes_layout->addStretch(1);
    atlas_rows->addRow(QStringLiteral("Sizes"), sizes_row);

    page_size_ = new QComboBox(atlas_body);
    page_size_->setObjectName(QStringLiteral("game_character.page_size"));
    page_size_->setAccessibleName(QStringLiteral("Page Size"));
    for (const int size : {1024, 2048, 4096, 8192})
      page_size_->addItem(QStringLiteral("%1 px").arg(size), size);
    bind_attribute_help(page_size_, QStringLiteral("game_character.page_size"));
    atlas_rows->addRow(QStringLiteral("Page Size"), page_size_);
    connect(page_size_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
      if (refreshing_ || index < 0) return;
      const auto size = static_cast<std::uint32_t>(page_size_->itemData(index).toInt());
      edit([size](core::GameCharacterIntent& settings) { settings.page_size = size; });
    });

    alpha_ = new QComboBox(atlas_body);
    alpha_->setObjectName(QStringLiteral("game_character.alpha"));
    alpha_->setAccessibleName(QStringLiteral("Alpha"));
    alpha_->addItem(QStringLiteral("Premultiplied"), int(core::GameCharacterAlpha::premultiplied));
    alpha_->addItem(QStringLiteral("Straight"), int(core::GameCharacterAlpha::straight));
    bind_attribute_help(alpha_, QStringLiteral("game_character.alpha"));
    atlas_rows->addRow(QStringLiteral("Alpha"), alpha_);
    connect(alpha_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
      if (refreshing_ || index < 0) return;
      const auto alpha = static_cast<core::GameCharacterAlpha>(alpha_->itemData(index).toInt());
      edit([alpha](core::GameCharacterIntent& settings) { settings.alpha = alpha; });
    });

    shared_atlas_ = new QLineEdit(atlas_body);
    shared_atlas_->setObjectName(QStringLiteral("game_character.shared_atlas"));
    shared_atlas_->setAccessibleName(QStringLiteral("Shared Atlas"));
    shared_atlas_->setPlaceholderText(QStringLiteral("None"));
    shared_atlas_->setMaxLength(int(core::kGameCharacterMaximumNameBytes));
    bind_attribute_help(shared_atlas_, QStringLiteral("game_character.shared_atlas"));
    atlas_rows->addRow(QStringLiteral("Shared Atlas"), shared_atlas_);
    connect(shared_atlas_, &QLineEdit::editingFinished, this, [this] {
      if (refreshing_) return;
      const auto text = shared_atlas_->text().trimmed().toStdString();
      edit([text](core::GameCharacterIntent& settings) { settings.shared_atlas = text; });
    });
  }
  // GAME-032: the SKINS group (open by default), under ATLAS.
  skins_ = new GameCharacterSkinsControls(editor_, changed_, failed_, body);
  layout->addWidget(skins_);
  // One undo step per finished edit (typing, a step or a scrub gesture).
  connect(scale_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (refreshing_) return;
    const double scale = scale_->value() / 100;
    edit([scale](core::GameCharacterIntent& settings) { settings.atlas_scale = scale; });
  });
  connect(padding_, &QDoubleSpinBox::editingFinished, this, [this] {
    if (refreshing_) return;
    const auto padding = static_cast<std::uint32_t>(std::lround(padding_->value()));
    edit([padding](core::GameCharacterIntent& settings) { settings.padding = padding; });
  });
  hide();
}

void GameCharacterControls::edit(const std::function<void(core::GameCharacterIntent&)>& change) {
  const auto* definition = editor_.session.document().characters.find(root_);
  if (!definition) return;
  auto settings = definition->game_export;
  change(settings);
  if (settings == definition->game_export) return;
  const auto result = editor_.drawing_layers.set_game_export(root_, std::move(settings));
  if (!result.ok) failed_(QString::fromStdString(result.message));
  QTimer::singleShot(0, this, [this] { changed_(); });
}

int GameCharacterControls::refresh() {
  const auto& document = editor_.session.document();
  const auto& selection = editor_.session.inspected_selection();
  // GAME-045: shown on a defined character's root only (one selected object).
  const auto* definition = selection.ordered.size() == 1 && selection.primary
                               ? document.characters.find(*selection.primary)
                               : nullptr;
  if (!definition) {
    hide();
    return 0;
  }
  root_ = definition->owner;
  refreshing_ = true;
  const auto& settings = definition->game_export;
  {
    const QSignalBlocker name_block(name_);
    const QSignalBlocker scale_block(scale_);
    const QSignalBlocker padding_block(padding_);
    const QSignalBlocker deformation_block(deformation_);
    const QSignalBlocker tolerance_block(tolerance_);
    if (!name_->hasFocus()) name_->setText(QString::fromStdString(settings.output_name));
    const auto root_name = document.name_of(root_);
    name_->setPlaceholderText(QString::fromUtf8(root_name.data(), qsizetype(root_name.size())));
    deformation_->setCurrentIndex(deformation_->findData(int(settings.deformation)));
    if (const auto* board = document.find_artboard(editor_.session.active_artboard_id()))
      tolerance_->setLengthUnit(board->settings.unit);
    tolerance_->setValue(settings.tolerance);
    scale_->setValue(settings.atlas_scale * 100);
    padding_->setValue(settings.padding);
    // GAME-044
    const std::array bits{core::kGameCharacterSizeHalf, core::kGameCharacterSizeOne, core::kGameCharacterSizeDouble};
    for (std::size_t i = 0; i < sizes_.size(); ++i) {
      const QSignalBlocker size_block(sizes_[i]);
      sizes_[i]->setChecked((settings.sizes & bits[i]) != 0);
    }
    const QSignalBlocker page_block(page_size_);
    const QSignalBlocker alpha_block(alpha_);
    const QSignalBlocker shared_block(shared_atlas_);
    page_size_->setCurrentIndex(page_size_->findData(int(settings.page_size)));
    alpha_->setCurrentIndex(alpha_->findData(int(settings.alpha)));
    if (!shared_atlas_->hasFocus()) shared_atlas_->setText(QString::fromStdString(settings.shared_atlas));
  }
  refreshing_ = false;
  skins_->refresh(root_);  // GAME-032
  show();
  return 9;
}

}  // namespace vecto::ui::windows
