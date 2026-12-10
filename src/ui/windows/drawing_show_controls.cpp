#include "drawing_show_controls.hpp"

#include "attribute_help.hpp"  // GAME-032
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/game_character_skins.hpp"  // GAME-032
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>  // GAME-032

#include <algorithm>

namespace vecto::ui::windows {

DrawingShowControls::DrawingShowControls(core::EditorServices& editor, std::function<void()> changed,
                                         std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("DrawingShowControls"));
  // GAME-032: the row, then the note shown while a Skin sets the drawing.
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  auto* layout = new QHBoxLayout;
  layout->setContentsMargins(0, 0, 0, 0);
  outer->addLayout(layout);
  auto* label = new QLabel(QStringLiteral("Show drawing"), this);
  combo_ = new QComboBox(this);
  combo_->setObjectName(QStringLiteral("attributeDrawingShow"));
  combo_->setAccessibleName(QStringLiteral("Show drawing"));
  combo_->setToolTip(QStringLiteral("Show one drawing instead of the timing, for mouths and blinks. "
                                    "Key it, or capture it in a Poses tag and drive it with a slider."));
  combo_->addItem(QStringLiteral("Follow Timing"), QString{});
  bind_combo_default(combo_, 0);  // Reset to Default: Follow Timing
  label->setBuddy(combo_);
  key_ = authored_property_key(editor_, std::string(core::kDrawingShow), changed_, failed_, combo_, this);
  layout->addWidget(key_);
  layout->addWidget(label);
  layout->addWidget(combo_, 1);
  connect(combo_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(core::kDrawingShow), combo_->itemData(index).toString().toStdString()}});
    if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
    if (changed_) changed_();
  });
  // GAME-032: while an active Skin lists this layer, the combo shows the Skin's drawing, is
  // disabled, and this line says why and where to change it (its own value and keys are kept).
  skin_note_ = new QLabel(this);
  skin_note_->setObjectName(QStringLiteral("DrawingShowSkinNote"));
  skin_note_->setWordWrap(true);
  skin_note_->hide();
  outer->addWidget(skin_note_);
}

void DrawingShowControls::refresh() {
  const auto& selection = editor_.session.inspected_selection().ordered;
  const auto& shown = editor_.session.displayed_document();
  const auto layer = [&](const core::Uuid& id) {
    const auto* group = shown.find_group(id);
    return group && group->drawing_sheet ? group : nullptr;
  };
  const bool layers = !selection.empty() && std::ranges::all_of(selection, layer);
  setVisible(layers);
  if (!layers) return;
  refreshing_ = true;
  const QSignalBlocker block(combo_);
  // Index 0 stays Follow Timing, the control's default.
  while (combo_->count() > 1) combo_->removeItem(combo_->count() - 1);
  // One layer lists its drawings; several share only Follow Timing.
  if (selection.size() == 1) {
    const auto* group = layer(selection.front());
    for (std::size_t i = 0; i < group->children.size(); ++i) {
      const auto& child = group->children[i];
      const auto name = shown.name_of(child);
      combo_->addItem(name.empty() ? QStringLiteral("Drawing %1").arg(i + 1) : QString::fromUtf8(name.data(), qsizetype(name.size())),
                      QString::fromStdString(child.text()));
    }
  }
  const auto& first = layer(selection.front())->drawing_sheet->show;
  const bool mixed = std::ranges::any_of(selection, [&](const core::Uuid& id) { return layer(id)->drawing_sheet->show != first; });
  set_combo_mixed(*combo_, mixed, combo_->findData(QString::fromStdString(first.text())));
  key_->refresh();
  // GAME-032: the shown drawing comes from an active Skin (one selected layer).
  const auto skin = selection.size() == 1 ? core::game_character_skin_override(shown, selection.front())
                                          : std::nullopt;
  combo_->setEnabled(!skin);
  skin_note_->setVisible(skin.has_value());
  combo_->setProperty(attribute_help_override_key, skin ? QStringLiteral("game_character.skin_override") : QString{});
  if (skin) {
    const auto root = shown.name_of(skin->owner);
    const auto skin_name = QString::fromUtf8(skin->skin.data(), qsizetype(skin->skin.size()));
    skin_note_->setText(QStringLiteral("Set by the Skin %1: Active Skin on %2.")
                            .arg(skin_name, QString::fromUtf8(root.data(), qsizetype(root.size()))));
    combo_->setProperty(attribute_help_override_argument_key, skin_name);
  }
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
