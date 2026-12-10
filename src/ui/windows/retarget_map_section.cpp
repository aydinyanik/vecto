#include "retarget_map_section.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "character_edit_state.hpp"
#include "retarget_part_trees.hpp"
#include "rig_synonym_settings.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/character_suggest.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QSignalBlocker>
#include <QtCore/QStringList>
#include <QtGui/QPainter>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace vecto::ui::windows {
namespace {

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

QString object_name(const core::Document& document, const core::Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? QStringLiteral("Unnamed") : text_of(name);
}

QString id_text(const core::Uuid& id) { return QString::fromStdString(id.text()); }

const core::CharacterChain* chain_in(const core::CharacterDefinition* definition, const core::Uuid& id) {
  if (!definition) return nullptr;
  const auto found = std::ranges::find(definition->chains, id, &core::CharacterChain::id);
  return found == definition->chains.end() ? nullptr : &*found;
}

QString parts_text(std::size_t count) {
  return count == 1 ? QStringLiteral("1 part") : QStringLiteral("%1 parts").arg(count);
}

// A chain's canvas colour (character_chain_color) as a bar at the left of its row.
class ChainSwatch final : public QWidget {
 public:
  ChainSwatch(QColor color, QWidget* parent) : QWidget(parent), color_(color) { setFixedWidth(6); }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color_);
    painter.drawRoundedRect(QRectF(1, 3, 4, height() - 6), 2, 2);
  }

 private:
  QColor color_;
};

// Widgets of a rebuilt list go once control returns to the event loop, so a row's own button may
// rebuild the list from its click.
void clear_grid(QGridLayout* grid) {
  while (auto* item = grid->takeAt(0)) {
    if (auto* widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
}

QPushButton* make_button(const QString& text, const QString& id, QWidget* parent) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(id);
  bind_attribute_help(button, id);
  return button;
}

// A suggestion row's Accept or Reject: the Objects panel's enable check or disable cross in its
// green or red, tinted for the current theme each time it paints.
class StateIconButton final : public QToolButton {
 public:
  StateIconButton(QStringView icon, QColor tint, const QString& name, const QString& id, QWidget* parent)
      : QToolButton(parent), icon_(icon.toString()), tint_(tint) {
    setObjectName(id);
    setAccessibleName(name);
    setAutoRaise(true);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(24, 24);
    bind_attribute_help(this, id);
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QToolButton::paintEvent(event);
    const QSize size(18, 18);
    const auto color = theme_color(tint_, this).name(QColor::HexRgb).toLatin1();
    const auto pixmap = ui_icon_pixmap(icon_, size, color, devicePixelRatioF());
    if (pixmap.isNull()) return;
    QPainter painter(this);
    painter.drawPixmap(QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size), pixmap);
  }

 private:
  QString icon_;
  QColor tint_;
};

QComboBox* make_combo(const QString& title, const QString& id, QWidget* parent) {
  auto* combo = new QComboBox(parent);
  combo->setObjectName(id);
  combo->setAccessibleName(title);
  bind_attribute_help(combo, id);
  return combo;
}

QLabel* dim_label(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  // Styled by the Retarget window's sheet (retargetNote), which follows the Interface theme.
  label->setProperty("retargetNote", true);
  label->setWordWrap(true);
  return label;
}

}  // namespace

RetargetMapSection::RetargetMapSection(core::EditorServices& editor,
                                       std::function<void(const core::ActionResult&)> after, QWidget* parent)
    : QWidget(parent), editor_(editor), after_(std::move(after)), draft_id_(core::make_uuid_v7()) {
  setObjectName(QStringLiteral("retargetMapSection"));
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(20);
  auto* pairs_column = new QVBoxLayout;
  auto* settings_column = new QVBoxLayout;
  layout->addLayout(pairs_column, 3);
  layout->addLayout(settings_column, 2);
  build_pairs_column(pairs_column);
  build_settings_column(settings_column);
  pairs_host_->installEventFilter(this);
  // The armed row follows the canvas (Escape, a click on the source) and the Character section's Pick.
  listen_character_edit(this, [this] {
    const auto& armed = retarget_canvas_state().armed;
    for (const auto& row : row_picks_)
      if (row.pick) row.pick->setChecked(row.chain == armed);
  });
  retarget_canvas_state().assign = [section = QPointer<RetargetMapSection>(this)](const core::Uuid& source_chain,
                                                                                  const core::Uuid& target_chain) {
    return section ? section->pair_from_canvas(source_chain, target_chain)
                   : QStringLiteral("Open the Retarget window to pair chains");
  };
}

bool RetargetMapSection::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::Leave && watched == pairs_host_) {
    set_retarget_hovered({});
  } else if (event->type() == QEvent::Enter && watched != pairs_host_) {
    if (const int at = pairs_->indexOf(static_cast<QWidget*>(watched)); at >= 0) {
      int line = 0, column = 0, rows = 0, columns = 0;
      pairs_->getItemPosition(at, &line, &column, &rows, &columns);
      // A row's controls sit on its first grid line and its note on the line below.
      const auto row = std::ranges::find_if(row_picks_, [line](const RowPick& pick) {
        return pick.line == line || pick.line + 1 == line;
      });
      set_retarget_hovered(row == row_picks_.end() ? core::Uuid{} : row->chain);
    }
  }
  return QWidget::eventFilter(watched, event);
}

void RetargetMapSection::build_pairs_column(QVBoxLayout* column) {
  pairs_title_ = new AttributeGroupTitle(QStringLiteral("Chain Pairs"), this);
  column->addWidget(pairs_title_);
  auto* buttons = new QHBoxLayout;
  suggest_ = make_button(QStringLiteral("Suggest"), QStringLiteral("animation.retarget.suggest"), this);
  mirror_ = make_button(QStringLiteral("Mirror"), QStringLiteral("animation.retarget.mirror"), this);
  buttons->addWidget(suggest_);
  buttons->addWidget(mirror_);
  buttons->addStretch();
  column->addLayout(buttons);
  connect(suggest_, &QPushButton::clicked, this, [this] { suggest(); });
  connect(mirror_, &QPushButton::clicked, this, [this] { mirror(); });

  // Suggested pairs wait here until they are accepted, all at once or row by row.
  pending_bar_ = new QWidget(this);
  auto* pending = new QHBoxLayout(pending_bar_);
  pending->setContentsMargins(0, 0, 0, 0);
  pending_text_ = new QLabel(pending_bar_);
  pending_text_->setObjectName(QStringLiteral("animation.retarget.suggest.note"));
  pending_text_->setWordWrap(true);
  pending->addWidget(pending_text_, 1);
  auto* accept_all = make_button(QStringLiteral("Accept All"), QStringLiteral("animation.retarget.suggest.accept_all"),
                                 pending_bar_);
  auto* reject_all = make_button(QStringLiteral("Reject All"), QStringLiteral("animation.retarget.suggest.reject_all"),
                                 pending_bar_);
  pending->addWidget(accept_all);
  pending->addWidget(reject_all);
  column->addWidget(pending_bar_);
  connect(accept_all, &QPushButton::clicked, this, [this] { accept(pending_); });
  connect(reject_all, &QPushButton::clicked, this, [this] {
    pending_.clear();
    suggest_note_.clear();
    rebuild_pairs();
  });

  pairs_host_ = new QWidget(this);
  pairs_ = new QGridLayout(pairs_host_);
  pairs_->setContentsMargins(0, 0, 0, 0);
  pairs_->setHorizontalSpacing(8);
  pairs_->setColumnStretch(3, 1);
  column->addWidget(pairs_host_);
  target_only_ = dim_label({}, this);
  target_only_->setObjectName(QStringLiteral("animation.retarget.target_only"));
  bind_attribute_help(target_only_, QStringLiteral("animation.retarget.target_only"));
  column->addWidget(target_only_);

  column->addWidget(new AttributeGroupTitle(QStringLiteral("Paired Parts"), this));
  trees_ = new RetargetPartTrees(this);
  bind_attribute_help(trees_, QStringLiteral("animation.retarget.trees"));
  column->addWidget(trees_);
  column->addStretch();
}

void RetargetMapSection::build_settings_column(QVBoxLayout* column) {
  column->addWidget(new AttributeGroupTitle(QStringLiteral("Root"), this));
  auto* form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  root_part_ = new QLabel(this);
  root_part_->setObjectName(QStringLiteral("animation.retarget.root_part"));
  root_part_->setWordWrap(true);
  bind_attribute_help(root_part_, QStringLiteral("animation.retarget.root_part"));
  form->addRow(QStringLiteral("Root Part"), root_part_);
  root_motion_ = make_combo(QStringLiteral("Root Motion"), QStringLiteral("animation.retarget.root_motion"), this);
  root_motion_->addItem(QStringLiteral("In Place"), QStringLiteral("in_place"));
  root_motion_->addItem(QStringLiteral("Relative"), QStringLiteral("relative"));
  root_motion_->addItem(QStringLiteral("Absolute"), QStringLiteral("absolute"));
  form->addRow(QStringLiteral("Root Motion"), root_motion_);
  facing_ = make_combo(QStringLiteral("Target Faces"), QStringLiteral("animation.retarget.facing"), this);
  facing_->addItem(QStringLiteral("Same Way"), QStringLiteral("same"));
  facing_->addItem(QStringLiteral("Opposite Way"), QStringLiteral("opposite"));
  faces_label_ = new QLabel(QStringLiteral("Target Faces"), this);
  form->addRow(faces_label_, facing_);
  column->addLayout(form);
  connect(root_motion_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    const auto motion = core::parse_root_motion(root_motion_->itemData(index).toString().toStdString());
    if (refreshing_ || !motion) return;
    edit([&](core::RetargetMap& map) { map.root_motion = *motion; });
  });
  connect(facing_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    const auto facing = core::parse_retarget_facing(facing_->itemData(index).toString().toStdString());
    if (refreshing_ || !facing) return;
    edit([&](core::RetargetMap& map) { map.facing = *facing; });
  });

  // Size Ratio shows the ratio playback uses: the measured one until a value is typed or scrubbed.
  // Reset (double-click the label, or the field's menu) returns to the measured ratio.
  auto* size_row = new QWidget(this);
  auto* size_line = new QHBoxLayout(size_row);
  size_line->setContentsMargins(0, 0, 0, 0);
  auto* field = ui::make_numeric_field(QStringLiteral("Size Ratio"), 1.0, {
      .object_name = QStringLiteral("animation.retarget.size_ratio"), .minimum = 0.01, .maximum = 100,
      .decimals = 3, .step = 0.01, .fine = 0.001, .keyboard_tracking = false}, size_row);
  size_ratio_ = field->editor();
  bind_attribute_help(size_ratio_, QStringLiteral("animation.retarget.size_ratio"));
  size_line->addWidget(field, 1);
  measured_ = dim_label({}, size_row);
  measured_->setObjectName(QStringLiteral("animation.retarget.size_ratio.measured"));
  bind_attribute_help(measured_, QStringLiteral("animation.retarget.size_ratio"));
  size_line->addWidget(measured_);
  column->addWidget(size_row);
  connect(size_ratio_, &QDoubleSpinBox::editingFinished, this, [this] { commit_size_ratio(); });
  size_ratio_->setStepFinishedCallback([this] { commit_size_ratio(); });
  size_ratio_->setEditingCanceledCallback([this] { refresh_root(); });
  size_ratio_->setResetCallback([this] {
    edit([](core::RetargetMap& map) { map.size_ratio.reset(); });
    refresh_root();
  });

  // The title's divider spans this column only, not the chain pairs beside it.
  auto* unpaired_box = new QWidget(this);
  unpaired_box->setProperty("attributeDividerInset", 0);
  auto* unpaired_box_layout = new QVBoxLayout(unpaired_box);
  unpaired_box_layout->setContentsMargins(0, 0, 0, 0);
  unpaired_title_ = new AttributeGroupTitle(QStringLiteral("Unpaired"), unpaired_box);
  unpaired_box_layout->addWidget(unpaired_title_);
  column->addWidget(unpaired_box);
  unpaired_host_ = new QWidget(this);
  unpaired_ = new QGridLayout(unpaired_host_);
  unpaired_->setContentsMargins(0, 0, 0, 0);
  unpaired_->setColumnStretch(0, 1);
  column->addWidget(unpaired_host_);
  column->addStretch();
}

const core::CharacterDefinition* RetargetMapSection::source_definition() const {
  return editor_.session.document().characters.find(source_);
}

const core::CharacterDefinition* RetargetMapSection::target_definition() const {
  return editor_.session.document().characters.find(target_);
}

const core::RetargetMap* RetargetMapSection::stored_map() const {
  return core::find_retarget_map(editor_.session.document(), source_, target_);
}

core::Uuid RetargetMapSection::ensure_map() {
  if (const auto* map = stored_map()) return map->id;
  core::Uuid created;
  const auto result = editor_.timeline.create_retarget_map(source_, target_, &created);
  if (!result.ok) {
    after_(result);
    return {};
  }
  map_.id = created;
  return created;
}

void RetargetMapSection::show_map(const core::Uuid& source, const core::Uuid& target, const core::Uuid& clip) {
  if (source != source_ || target != target_) {
    pending_.clear();
    suggest_note_.clear();
  }
  source_ = source;
  target_ = target;
  clip_ = clip;
  const auto& document = editor_.session.document();
  if (const auto* stored = stored_map()) {
    map_ = *stored;
  } else {
    map_ = {};
    map_.id = draft_id_;
    map_.source = source;
    map_.target = target;
  }
  const auto* entry = clip.empty() ? nullptr : document.find_animation_source(clip);
  report_ = core::retarget_map_report(document, map_, entry);
  // Suggestions already in the map, or naming chains that are gone, are no longer pending.
  std::erase_if(pending_, [&](const core::RetargetChainPair& pair) {
    return std::ranges::find(map_.pairs, pair) != map_.pairs.end() ||
           !chain_in(source_definition(), pair.source_chain) || !chain_in(target_definition(), pair.target_chain);
  });
  rebuild_pairs();
  refresh_root();
  rebuild_unpaired();
  const auto* from = source_definition();
  const auto* to = target_definition();
  if (from && to) trees_->show_parts(document, *from, *to, report_);
}

void RetargetMapSection::rebuild_pairs() {
  clear_grid(pairs_);
  row_picks_.clear();
  const auto& document = editor_.session.document();
  const auto* source = source_definition();
  const auto* target = target_definition();
  pairs_title_->setText(QStringLiteral("Chain Pairs (%1 → %2)")
                            .arg(object_name(document, source_), object_name(document, target_)));
  if (!pending_.empty())
    pending_text_->setText(pending_.size() == 1 ? QStringLiteral("1 suggested pair, not applied yet.")
                                                : QStringLiteral("%1 suggested pairs, not applied yet.").arg(pending_.size()));
  else
    pending_text_->setText(suggest_note_);
  pending_bar_->setVisible(!pending_.empty() || !suggest_note_.isEmpty());
  for (auto* button : pending_bar_->findChildren<QPushButton*>()) button->setVisible(!pending_.empty());
  mirror_->setEnabled(!map_.pairs.empty());
  if (!source || !target) return;
  if (source->chains.empty()) {
    pairs_->addWidget(dim_label(QStringLiteral("%1 has no chains. Add them in its Character section.")
                                    .arg(object_name(document, source_)),
                                pairs_host_),
                      0, 0, 1, 9);
  }
  for (std::size_t index = 0; index < source->chains.size(); ++index) add_pair_row(index, 2 * int(index));
  // Pointing at any cell of a row draws its chains stronger on the canvas.
  for (int at = 0; at < pairs_->count(); ++at)
    if (auto* cell = pairs_->itemAt(at)->widget()) cell->installEventFilter(this);
  QStringList own;
  for (const auto& chain : report_.target_only_chains)
    if (const auto* entry = chain_in(target, chain)) own << text_of(entry->name);
  target_only_->setText(own.isEmpty() ? QString{}
                                      : QStringLiteral("%1 keeps its own animation on %2.")
                                            .arg(object_name(document, target_), own.join(QStringLiteral(", "))));
  target_only_->setHidden(own.isEmpty());
}

void RetargetMapSection::add_pair_row(std::size_t index, int line) {
  const auto& source = *source_definition();
  const auto& target = *target_definition();
  const auto& chain = source.chains[index];
  const auto pair = std::ranges::find(map_.pairs, chain.id, &core::RetargetChainPair::source_chain);
  const bool paired = pair != map_.pairs.end();
  auto* host = pairs_host_;

  pairs_->addWidget(new ChainSwatch(QColor::fromRgba(character_chain_color(index)), host), line, 0, 2, 1);
  auto* name_cell = new QWidget(host);
  auto* name_line = new QHBoxLayout(name_cell);
  name_line->setContentsMargins(0, 0, 0, 0);
  name_line->setSpacing(4);
  auto* name = new QLabel(text_of(chain.name), name_cell);
  name->setObjectName(QStringLiteral("animation.retarget.pair"));
  auto bold = name->font();
  bold.setBold(true);
  name->setFont(bold);
  bind_attribute_help(name, QStringLiteral("animation.retarget.pair"));
  name_line->addWidget(name);
  name_line->addStretch(1);
  // Pick, like the Character section's chain Pick: a click on the target's canvas parts pairs this row.
  auto* pick = new QToolButton(name_cell);
  pick->setObjectName(QStringLiteral("animation.retarget.pair.pick"));
  set_icon_button(pick, u"crosshair", QString(), {16, 16});
  pick->setFixedSize(24, 24);
  pick->setCheckable(true);
  pick->setAutoRaise(true);
  pick->setAccessibleName(QStringLiteral("Pick the target chain for %1 on the canvas").arg(text_of(chain.name)));
  pick->setChecked(retarget_canvas_state().armed == chain.id);
  bind_attribute_help(pick, QStringLiteral("animation.retarget.pair.pick"));
  connect(pick, &QToolButton::clicked, this, [source_chain = chain.id](bool on) {
    set_retarget_armed(on ? source_chain : core::Uuid{});
  });
  name_line->addWidget(pick);
  row_picks_.push_back({chain.id, pick, line});
  pairs_->addWidget(name_cell, line, 1);
  pairs_->addWidget(new QLabel(QStringLiteral("→"), host), line, 2);

  auto* chosen = make_combo(QStringLiteral("Target chain for %1").arg(text_of(chain.name)),
                            QStringLiteral("animation.retarget.pair.target"), host);
  chosen->addItem(QStringLiteral("Not paired"), QString{});
  for (const auto& entry : target.chains) chosen->addItem(text_of(entry.name), id_text(entry.id));
  chosen->setCurrentIndex(paired ? std::max(0, chosen->findData(id_text(pair->target_chain))) : 0);
  pairs_->addWidget(chosen, line, 3);
  connect(chosen, qOverload<int>(&QComboBox::activated), this, [this, chosen, source_chain = chain.id](int at) {
    set_pair_target(source_chain, core::Uuid{chosen->itemData(at).toString().toStdString()});
  });

  const auto* target_chain = paired ? chain_in(&target, pair->target_chain) : nullptr;
  auto* parts = dim_label(target_chain ? QStringLiteral("%1 → %2").arg(chain.parts.size()).arg(parts_text(target_chain->parts.size()))
                                       : QString{},
                          host);
  parts->setWordWrap(false);
  pairs_->addWidget(parts, line, 4);

  auto* transfer = make_combo(QStringLiteral("Transfer for %1").arg(text_of(chain.name)),
                              QStringLiteral("animation.retarget.pair.transfer"), host);
  transfer->addItem(QStringLiteral("Rotation"), QStringLiteral("rotation"));
  transfer->addItem(QStringLiteral("IK"), QStringLiteral("ik"));
  transfer->addItem(QStringLiteral("Off"), QStringLiteral("off"));
  if (paired)
    transfer->setCurrentIndex(std::max(0, transfer->findData(text_of(core::retarget_transfer_name(pair->transfer)))));
  transfer->setEnabled(paired);
  pairs_->addWidget(transfer, line, 5);
  connect(transfer, qOverload<int>(&QComboBox::activated), this, [this, transfer, source_chain = chain.id](int at) {
    const auto value = core::parse_retarget_transfer(transfer->itemData(at).toString().toStdString());
    if (!value) return;
    edit([&](core::RetargetMap& map) {
      for (auto& entry : map.pairs)
        if (entry.source_chain == source_chain) entry.transfer = *value;
    });
  });
  const bool carries = paired && pair->transfer != core::RetargetTransfer::off;

  auto* translation = make_combo(QStringLiteral("Translation for %1").arg(text_of(chain.name)),
                                 QStringLiteral("animation.retarget.pair.translation"), host);
  translation->addItem(QStringLiteral("Scaled"), QStringLiteral("scaled"));
  translation->addItem(QStringLiteral("Absolute"), QStringLiteral("absolute"));
  translation->addItem(QStringLiteral("None"), QStringLiteral("none"));
  if (paired)
    translation->setCurrentIndex(
        std::max(0, translation->findData(text_of(core::retarget_translation_name(pair->translation)))));
  translation->setEnabled(carries);
  pairs_->addWidget(translation, line, 6);
  connect(translation, qOverload<int>(&QComboBox::activated), this,
          [this, translation, source_chain = chain.id](int at) {
            const auto value = core::parse_retarget_translation(translation->itemData(at).toString().toStdString());
            if (!value) return;
            edit([&](core::RetargetMap& map) {
              for (auto& entry : map.pairs)
                if (entry.source_chain == source_chain) entry.translation = *value;
            });
          });

  // Ratio shows the chain-length ratio playback uses; Reset returns to the measured one.
  const auto row_report = std::ranges::find_if(report_.pairs, [&](const core::RetargetPairReport& entry) {
    return entry.pair.source_chain == chain.id;
  });
  const double shown_ratio = row_report != report_.pairs.end() && row_report->ratio > 0.0 ? row_report->ratio : 1.0;
  auto* ratio_field = ui::make_numeric_field(QStringLiteral("Ratio"), shown_ratio, {
      .object_name = QStringLiteral("animation.retarget.pair.ratio"), .minimum = 0.01, .maximum = 100,
      .decimals = 3, .step = 0.01, .fine = 0.001, .keyboard_tracking = false}, host);
  auto* ratio = ratio_field->editor();
  {
    const QSignalBlocker blocker(ratio);
    ratio->setValue(shown_ratio);
  }
  bind_attribute_help(ratio, QStringLiteral("animation.retarget.pair.ratio"));
  ratio->setAccessibleName(QStringLiteral("Ratio for %1").arg(text_of(chain.name)));
  ratio_field->setEnabled(carries);
  pairs_->addWidget(ratio_field, line, 7);
  const auto commit_ratio = [this, ratio, shown_ratio, source_chain = chain.id] {
    // The field shows 3 decimals: an unchanged field reads back the shown ratio rounded.
    const double value = ratio->value();
    if (std::abs(value - shown_ratio) < 5e-4) return;
    edit([&](core::RetargetMap& map) {
      for (auto& entry : map.pairs)
        if (entry.source_chain == source_chain) entry.ratio = value;
    });
  };
  connect(ratio, &QDoubleSpinBox::editingFinished, this, commit_ratio);
  ratio->setStepFinishedCallback(commit_ratio);
  ratio->setResetCallback([this, source_chain = chain.id] {
    edit([&](core::RetargetMap& map) {
      for (auto& entry : map.pairs)
        if (entry.source_chain == source_chain) entry.ratio.reset();
    });
  });

  // The note: a pending suggestion with Accept and Reject, else what playing this row does.
  auto* note_host = new QWidget(host);
  auto* note = new QHBoxLayout(note_host);
  note->setContentsMargins(0, 0, 0, 0);
  const auto suggested = std::ranges::find(pending_, chain.id, &core::RetargetChainPair::source_chain);
  if (suggested != pending_.end()) {
    const auto* proposal = chain_in(&target, suggested->target_chain);
    auto* text = new QLabel(QStringLiteral("Suggested: %1").arg(proposal ? text_of(proposal->name) : QString{}),
                            note_host);
    text->setObjectName(QStringLiteral("animation.retarget.pair.suggested"));
    bind_attribute_help(text, QStringLiteral("animation.retarget.pair.suggested"));
    note->addWidget(text);
    note->addStretch(1);
    auto* accept_one = new StateIconButton(u"check", QColor(QStringLiteral("#20E060")), QStringLiteral("Accept"),
                                           QStringLiteral("animation.retarget.pair.accept"), note_host);
    auto* reject_one = new StateIconButton(u"x", QColor(QStringLiteral("#FF3838")), QStringLiteral("Reject"),
                                           QStringLiteral("animation.retarget.pair.reject"), note_host);
    note->addWidget(accept_one);
    note->addWidget(reject_one);
    connect(accept_one, &QToolButton::clicked, this, [this, proposal_pair = *suggested] { accept({proposal_pair}); });
    connect(reject_one, &QToolButton::clicked, this, [this, source_chain = chain.id] { reject(source_chain); });
  } else {
    QStringList notes;
    const auto row = std::ranges::find_if(report_.pairs, [&](const core::RetargetPairReport& entry) {
      return entry.pair.source_chain == chain.id;
    });
    if (paired && row != report_.pairs.end()) {
      if (!row->problem.empty()) notes << QStringLiteral("⚠ %1").arg(text_of(row->problem));
      if (row->pair.transfer == core::RetargetTransfer::ik && !row->driven_ik_tags.empty())
        notes << QStringLiteral("IK follows the source");
      else if (!row->held_ik_tags.empty())
        notes << QStringLiteral("IK off while playing");
      if (row->by_fraction && row->pair.transfer != core::RetargetTransfer::off)
        notes << QStringLiteral("Parts matched by length");
      if (row->pair.ratio)
        notes << QStringLiteral("Ratio set by hand; measured %1").arg(row->measured_ratio, 0, 'f', 2);
      if (notes.isEmpty()) notes << QStringLiteral("✓");
    } else if (!paired) {
      const auto listed = std::ranges::find_if(report_.unpaired, [&](const core::RetargetUnpaired& item) {
        return item.kind == core::RetargetItemKind::chain && item.item == chain.id;
      });
      if (listed != report_.unpaired.end()) notes << (listed->skipped ? QStringLiteral("Skipped") : QStringLiteral("⚠ Not paired"));
      else if (!clip_.empty()) notes << QStringLiteral("Not moved by the clip");
    }
    if (notes.isEmpty()) {
      delete note_host;
      return;
    }
    auto* text = dim_label(notes.join(QStringLiteral("; ")), note_host);
    text->setObjectName(QStringLiteral("animation.retarget.pair.note"));
    bind_attribute_help(text, QStringLiteral("animation.retarget.pair.note"));
    note->addWidget(text, 1);
    // A row that plays as it should shows only its tick, beside the controls.
    if (notes == QStringList{QStringLiteral("✓")}) {
      pairs_->addWidget(note_host, line, 8);
      return;
    }
  }
  pairs_->addWidget(note_host, line + 1, 1, 1, 8);
}

void RetargetMapSection::refresh_root() {
  const QSignalBlocker motion_blocker(root_motion_);
  const QSignalBlocker facing_blocker(facing_);
  refreshing_ = true;
  const auto& document = editor_.session.document();
  root_part_->setText(report_.source_root.empty()
                          ? QString{}
                          : QStringLiteral("%1 → %2").arg(object_name(document, report_.source_root),
                                                          object_name(document, report_.target_root)));
  root_motion_->setCurrentIndex(
      root_motion_->findData(QString::fromStdString(std::string(core::root_motion_name(map_.root_motion)))));
  faces_label_->setText(QStringLiteral("%1 Faces").arg(object_name(document, target_)));
  facing_->setCurrentIndex(map_.facing == core::RetargetFacing::opposite ? 1 : 0);
  if (!size_ratio_->typingActive()) {
    const QSignalBlocker ratio_blocker(size_ratio_);
    size_ratio_->setValue(report_.size_ratio > 0.0 ? report_.size_ratio : 1.0);
  }
  if (report_.measured_size_ratio <= 0.0)
    measured_->setText(map_.size_ratio ? QStringLiteral("Set by hand; sizes cannot be measured")
                                       : QStringLiteral("Sizes cannot be measured"));
  else if (map_.size_ratio)
    measured_->setText(QStringLiteral("Set by hand; measured %1").arg(report_.measured_size_ratio, 0, 'f', 2));
  else
    measured_->setText(QStringLiteral("Measured"));
  refreshing_ = false;
}

void RetargetMapSection::commit_size_ratio() {
  if (refreshing_) return;
  const double value = size_ratio_->value();
  if (std::abs(value - report_.size_ratio) < 1e-9) return;
  edit([value](core::RetargetMap& map) { map.size_ratio = value; });
}

void RetargetMapSection::rebuild_unpaired() {
  clear_grid(unpaired_);
  const auto& document = editor_.session.document();
  const auto count = std::ranges::count_if(report_.unpaired, [](const auto& item) { return !item.skipped; });
  unpaired_title_->setText(count ? QStringLiteral("Unpaired (%1)").arg(count) : QStringLiteral("Unpaired"));
  int line = 0;
  std::vector<const core::RetargetUnpaired*> later;
  for (const auto& item : report_.unpaired) {
    if (item.kind == core::RetargetItemKind::later) {
      later.push_back(&item);
      continue;
    }
    auto label = text_of(item.name);
    if (item.kind == core::RetargetItemKind::chain)
      label += QStringLiteral("  (%1 chain)").arg(object_name(document, source_));
    auto* name = new QLabel(label, unpaired_host_);
    name->setWordWrap(true);
    unpaired_->addWidget(name, line, 0);
    auto* skip = new QCheckBox(QStringLiteral("Skip"), unpaired_host_);
    skip->setObjectName(QStringLiteral("animation.retarget.unpaired.skip"));
    skip->setAccessibleName(QStringLiteral("Skip %1").arg(label));
    bind_attribute_help(skip, QStringLiteral("animation.retarget.unpaired.skip"));
    skip->setChecked(item.skipped);
    unpaired_->addWidget(skip, line, 1);
    connect(skip, &QCheckBox::clicked, this, [this, id = item.item](bool on) {
      edit([&](core::RetargetMap& map) {
        std::erase(map.skipped, id);
        if (on) map.skipped.push_back(id);
      });
    });
    ++line;
  }
  // Drawings and controls arrive in a later slice; one Skip covers them all.
  if (!later.empty()) {
    auto* group = new QLabel(QStringLiteral("Drawings and controls (a later version carries them)"), unpaired_host_);
    group->setWordWrap(true);
    unpaired_->addWidget(group, line, 0);
    auto* skip = new QCheckBox(QStringLiteral("Skip"), unpaired_host_);
    skip->setObjectName(QStringLiteral("animation.retarget.unpaired.skip_later"));
    skip->setAccessibleName(QStringLiteral("Skip drawings and controls"));
    bind_attribute_help(skip, QStringLiteral("animation.retarget.unpaired.skip_later"));
    skip->setChecked(map_.skip_later);
    unpaired_->addWidget(skip, line, 1);
    connect(skip, &QCheckBox::clicked, this, [this](bool on) {
      edit([on](core::RetargetMap& map) { map.skip_later = on; });
    });
    ++line;
    for (const auto* item : later) unpaired_->addWidget(dim_label(QStringLiteral("   ") + text_of(item->name), unpaired_host_), line++, 0);
  }
  if (line == 0) unpaired_->addWidget(dim_label(QStringLiteral("Nothing unpaired."), unpaired_host_), 0, 0);
}

void RetargetMapSection::suggest() {
  auto suggestions = core::suggest_retarget_pairs(editor_.session.document(), map_, installed_rig_synonyms());
  std::erase_if(suggestions, [&](const core::RetargetChainPair& pair) {
    return std::ranges::find(map_.pairs, pair) != map_.pairs.end();
  });
  pending_ = std::move(suggestions);
  suggest_note_ = pending_.empty() ? QStringLiteral("Suggest found no new pairs.") : QString{};
  rebuild_pairs();
}

void RetargetMapSection::mirror() {
  const auto mirrored = core::mirror_retarget_pairs(editor_.session.document(), map_, installed_rig_synonyms());
  if (mirrored.pairs == map_.pairs) {
    suggest_note_ = QStringLiteral("Mirror found no other side to pair.");
    pending_.clear();
    rebuild_pairs();
    return;
  }
  suggest_note_.clear();
  edit([&](core::RetargetMap& map) { map.pairs = mirrored.pairs; });
}

void RetargetMapSection::accept(const std::vector<core::RetargetChainPair>& pairs) {
  const auto accepted = pairs;  // `pairs` may be pending_ itself
  for (const auto& pair : accepted) std::erase(pending_, pair);
  suggest_note_.clear();
  edit([&](core::RetargetMap& map) {
    for (const auto& pair : accepted) {
      std::erase_if(map.pairs, [&](const core::RetargetChainPair& entry) {
        return entry.source_chain == pair.source_chain || entry.target_chain == pair.target_chain;
      });
      map.pairs.push_back(pair);
    }
  });
  rebuild_pairs();
}

void RetargetMapSection::reject(const core::Uuid& source_chain) {
  std::erase_if(pending_, [&](const auto& pair) { return pair.source_chain == source_chain; });
  rebuild_pairs();
}

void RetargetMapSection::set_pair_target(const core::Uuid& source_chain, const core::Uuid& picked) {
  std::erase_if(pending_, [&](const auto& entry) { return entry.source_chain == source_chain; });
  edit([&](core::RetargetMap& map) {
    // The row keeps its Transfer and Translation; a Ratio typed for the old chain does not carry over.
    core::RetargetChainPair pair;
    if (const auto old = std::ranges::find(map.pairs, source_chain, &core::RetargetChainPair::source_chain);
        old != map.pairs.end())
      pair = *old;
    pair.source_chain = source_chain;
    pair.target_chain = picked;
    pair.ratio.reset();
    // A target chain answers for one source chain: picking it here takes it from another row.
    std::erase_if(map.pairs, [&](const core::RetargetChainPair& entry) {
      return entry.source_chain == source_chain || (!picked.empty() && entry.target_chain == picked);
    });
    if (!picked.empty()) map.pairs.push_back(std::move(pair));
  });
}

QString RetargetMapSection::pair_from_canvas(const core::Uuid& source_chain, const core::Uuid& target_chain) {
  const auto* from = chain_in(source_definition(), source_chain);
  const auto* to = chain_in(target_definition(), target_chain);
  if (!from || !to) return QStringLiteral("That chain is gone · the map is unchanged");
  const auto is_paired = [&] {
    const auto* map = stored_map();
    return map && std::ranges::any_of(map->pairs, [&](const core::RetargetChainPair& pair) {
      return pair.source_chain == source_chain && pair.target_chain == target_chain;
    });
  };
  const auto names = QStringLiteral("%1 → %2").arg(text_of(from->name), text_of(to->name));
  if (is_paired()) return QStringLiteral("%1 is already paired · Escape ends picking").arg(names);
  // The window rebuilds from the event loop; a second click before that edits the stored map.
  if (const auto* stored = stored_map()) map_ = *stored;
  set_pair_target(source_chain, target_chain);
  if (!is_paired()) return QStringLiteral("%1 could not be paired · the map is unchanged").arg(names);
  return QStringLiteral("Paired %1 · click a part of %2 to pick another row · Escape ends picking")
      .arg(names, object_name(editor_.session.document(), source_));
}

void RetargetMapSection::edit(const std::function<void(core::RetargetMap&)>& change) {
  if (refreshing_) return;
  auto map = map_;
  change(map);
  if (map == map_) return;
  if (!stored_map()) {
    const auto id = ensure_map();
    if (id.empty()) return;
    map.id = id;
  }
  after_(editor_.timeline.set_retarget_map(map));
}

}  // namespace vecto::ui::windows
