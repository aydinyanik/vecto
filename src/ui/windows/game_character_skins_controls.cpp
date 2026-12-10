#include "game_character_skins_controls.hpp"

#include "attribute_help.hpp"
#include "attribute_list_row.hpp"
#include "collapsible_attribute_section.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "product_dialog.hpp"
#include "property_reset.hpp"
#include "ui_icons.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/game_character_skins.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {

namespace {

QString text_of(std::string_view text) {
  return QString::fromUtf8(text.data(), qsizetype(text.size()));
}

}  // namespace

GameCharacterSkinsControls::GameCharacterSkinsControls(core::EditorServices& editor, std::function<void()> changed,
                                                       std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("gameCharacterSkins"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  // The folding group, open by default; the Attributes panel remembers the fold.
  auto* body = new QWidget(this);
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(4, 0, 4, 4);
  layout->setSpacing(4);
  auto* section = new CollapsibleAttributeSection(QStringLiteral("Skins"), body, this);
  section->setDefaultExpanded(true);
  bind_attribute_help(section->findChild<QToolButton*>(QStringLiteral("attributeSectionHeader")),
                      QStringLiteral("game_character.skins"));
  outer->addWidget(section);

  // Active Skin: keyable (Step) through the shared authored-field binding, as Show drawing.
  active_row_ = new QWidget(body);
  auto* active_line = new QHBoxLayout(active_row_);
  active_line->setContentsMargins(0, 0, 0, 0);
  auto* label = new QLabel(QStringLiteral("Active Skin"), active_row_);
  active_ = new QComboBox(active_row_);
  active_->setObjectName(QStringLiteral("game_character.active_skin"));
  active_->setAccessibleName(QStringLiteral("Active Skin"));
  active_->addItem(QStringLiteral("None"), QString{});
  bind_combo_default(active_, 0);  // Reset to Default: None
  bind_attribute_help(active_, QStringLiteral("game_character.active_skin"));
  label->setBuddy(active_);
  key_ = authored_property_key(editor_, std::string(core::kGameCharacterActiveSkin), changed_, failed_, active_,
                               active_row_);
  active_line->addWidget(key_);
  active_line->addWidget(label);
  active_line->addWidget(active_, 1);
  layout->addWidget(active_row_);
  connect(active_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(core::kGameCharacterActiveSkin), active_->itemData(index).toString().toStdString()}});
    after(result.ok, result.message);
  });

  // The Skin rows, in the order they were made.
  auto* rows = new QWidget(body);
  rows_layout_ = new QVBoxLayout(rows);
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(2);
  layout->addWidget(rows);

  empty_ = new QLabel(QStringLiteral("No Skins yet. Pick a drawing in each Drawing Layer's Show drawing, "
                                     "then New Skin from Current."), body);
  empty_->setObjectName(QStringLiteral("game_character.skin_empty"));
  empty_->setWordWrap(true);
  empty_->setForegroundRole(QPalette::PlaceholderText);
  layout->addWidget(empty_);

  new_skin_ = new QPushButton(QStringLiteral("New Skin from Current"), body);
  new_skin_->setObjectName(QStringLiteral("game_character.skin_new"));
  bind_attribute_help(new_skin_, QStringLiteral("game_character.skin_new"));
  layout->addWidget(new_skin_);
  connect(new_skin_, &QPushButton::clicked, this, [this] {
    const auto result = editor_.drawing_layers.new_game_character_skin(root_);
    after(result.ok, result.message);
  });
  hide();
}

void GameCharacterSkinsControls::after(bool ok, const std::string& message) {
  if (!ok && failed_) failed_(QString::fromStdString(message));
  QTimer::singleShot(0, this, [this] {
    if (changed_) changed_();
  });
}

void GameCharacterSkinsControls::refresh(const core::Uuid& root) {
  const auto& document = editor_.session.document();
  const auto* definition = document.characters.find(root);
  setVisible(definition != nullptr);
  if (!definition) return;
  root_ = root;
  refreshing_ = true;
  const auto& skins = definition->game_export.skins;
  {
    const QSignalBlocker block(active_);
    while (active_->count() > 1) active_->removeItem(active_->count() - 1);
    for (const auto& skin : skins) active_->addItem(text_of(skin.name), QString::fromStdString(skin.id.text()));
    // The shown frame's value (keys included).
    const auto* shown = editor_.session.displayed_document().characters.find(root);
    const auto& value = shown ? shown->game_export.active_skin : definition->game_export.active_skin;
    active_->setCurrentIndex(std::max(0, active_->findData(QString::fromStdString(value.text()))));
  }
  active_row_->setVisible(!skins.empty());
  key_->refresh();
  rebuild_rows();
  empty_->setVisible(skins.empty());
  // Disabled when no Drawing Layer picks a drawing; the tooltip then says so first.
  bool picks = false;
  const auto& shown = editor_.session.displayed_document();
  for (const auto& layer : core::game_character_drawing_layers(shown, root))
    picks = picks || !shown.find_group(layer)->drawing_sheet->show.empty();
  new_skin_->setEnabled(picks);
  new_skin_->setProperty(attribute_help_override_key,
                         picks ? QString{} : QStringLiteral("game_character.skin_new_disabled"));
  refreshing_ = false;
}

void GameCharacterSkinsControls::rebuild_rows() {
  for (auto* row : rows_) row->deleteLater();
  rows_.clear();
  const auto& document = editor_.session.document();
  const auto* definition = document.characters.find(root_);
  if (!definition) return;
  const auto* shown = editor_.session.displayed_document().characters.find(root_);
  const auto& active = shown ? shown->game_export.active_skin : definition->game_export.active_skin;
  for (const auto& skin : definition->game_export.skins) {
    const auto id = skin.id;
    const auto name = text_of(skin.name);
    auto* row = new AttributeListRow(QColor(), QColor(), [](Qt::KeyboardModifiers) {}, rows_layout_->parentWidget());
    row->setObjectName(QStringLiteral("game_character.skin_row"));
    row->setAccessibleName(QStringLiteral("Skin %1").arg(name));
    row->setMinimumHeight(28);
    // The row's button sits flat until hovered, as in the Actions and Events lists.
    row->setStyleSheet(QStringLiteral("QLabel { background: transparent; }"
                                      "QToolButton:!hover:!pressed { background: transparent; border-color: transparent; }"));
    row->set_active(skin.id == active);
    bind_attribute_help(row, QStringLiteral("game_character.skin_row"));
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(6, 2, 4, 2);
    line->setSpacing(6);
    auto* title = new QLabel(name, row);
    title->setObjectName(QStringLiteral("game_character.skin_name"));
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    line->addWidget(title);
    auto* detail = new QLabel(text_of(core::game_character_skin_summary(document, skin)), row);
    detail->setObjectName(QStringLiteral("game_character.skin_detail"));
    detail->setForegroundRole(QPalette::PlaceholderText);
    // A narrow panel clips the pairs rather than widening the section.
    detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    line->addWidget(detail, 1);
    auto* more = new QToolButton(row);
    more->setObjectName(QStringLiteral("game_character.skin_menu"));
    set_icon_button(more, u"ellipsis", QString(), {16, 16});
    more->setFixedSize(24, 24);
    more->setAutoRaise(true);
    more->setAccessibleName(QStringLiteral("%1 commands").arg(name));
    bind_attribute_help(more, QStringLiteral("game_character.skin_menu"));
    connect(more, &QToolButton::clicked, this, [this, id, more] { row_menu(id, more); });
    line->addWidget(more);
    rows_.push_back(row);
    rows_layout_->addWidget(row);
  }
}

void GameCharacterSkinsControls::row_menu(const core::Uuid& skin, QWidget* anchor) {
  const auto* definition = editor_.session.document().characters.find(root_);
  if (!definition) return;
  const auto* found = core::find_game_character_skin(definition->game_export.skins, skin);
  if (!found) return;
  const auto root = root_;
  const auto current = text_of(found->name);
  QMenu menu(this);
  const auto* rename = menu.addAction(QStringLiteral("Rename…"));
  const auto* remove = menu.addAction(QStringLiteral("Delete"));
  const auto* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (chosen == rename) {
    const auto name = prompt_text(this, QStringLiteral("Rename Skin"), QStringLiteral("Name"), current,
                                  QStringLiteral("Rename"));
    if (!name || name->trimmed().isEmpty()) return;
    const auto result = editor_.drawing_layers.rename_game_character_skin(root, skin, name->trimmed().toStdString());
    after(result.ok, result.message);
  } else if (chosen == remove) {
    const auto result = editor_.drawing_layers.delete_game_character_skin(root, skin);
    after(result.ok, result.message);
  }
}

}  // namespace vecto::ui::windows
