#include "artboard_preset_dialog.hpp"
#include "attribute_help.hpp"

namespace vecto::ui::windows {

ArtboardPresetDialog::ArtboardPresetDialog(const core::ArtboardIntent& board,
    std::function<bool(const core::ArtboardIntent&, core::ResizeAnchor, bool)> apply,
    QWidget* parent)
  : QDialog(parent), draft_(board), apply_(std::move(apply)), presets_(all_artboard_presets()) {
  setObjectName(QStringLiteral("artboardPresetDialog"));
  setWindowTitle(QStringLiteral("Artboard size & presets"));
  setPalette(product_palette());
  setStyleSheet(product_theme() + artboard_preset_theme());
  setMinimumSize(880, 560);
  QSize initial_size(1040, 720);
  if (parentWidget()) initial_size = initial_size.boundedTo(parentWidget()->window()->size());
  if (const auto* target_screen = parentWidget() ? parentWidget()->screen() : screen())
    initial_size = initial_size.boundedTo(target_screen->availableGeometry().size() - QSize(40, 60));
  resize(initial_size);
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(1, 1, 1, 1);
  root->setSpacing(0);

  auto* header = new WindowHeader(this, true);
  header->setFixedHeight(36);
  auto* title_row = new QHBoxLayout(header);
  title_row->setContentsMargins(20, 0, 52, 0);
  auto* title = new QLabel(windowTitle(), header);
  title->setObjectName(QStringLiteral("artboardPresetHeading"));
  title_row->addWidget(title);
  root->addWidget(header);
  root->addWidget(divider(Qt::Horizontal));

  auto* body = new QHBoxLayout;
  body->setSpacing(0);
  root->addLayout(body, 1);
  auto* navigation = new QWidget(this);
  navigation->setFixedWidth(180);
  auto* left = new QVBoxLayout(navigation);
  left->setContentsMargins(12, 12, 12, 12);
  left->setSpacing(10);
  search_ = new QLineEdit(navigation);
  search_->setObjectName(QStringLiteral("artboardPresetSearch"));
  search_->setPlaceholderText(QStringLiteral("Search presets…"));
  search_->setAccessibleName(QStringLiteral("Search artboard presets"));
  search_->addAction(ui_icon(u"search", {18, 18}, "#A6A8A1", devicePixelRatioF()), QLineEdit::LeadingPosition);
  left->addWidget(search_);
  categories_ = new QListWidget(navigation);
  categories_->setAccessibleName(QStringLiteral("Preset categories"));
  categories_->setIconSize({16, 16});
  categories_->setSpacing(3);
  categories_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  add_category("All presets", "All", u"grid");
  add_category("Print", "Print", u"file");
  add_category("Social media", "Social", u"camera");
  add_category("Web & devices", "Web & devices", u"monitor");
  add_category("Video", "Video", u"video");
  auto* separator = new QListWidgetItem(categories_);
  separator->setFlags(Qt::NoItemFlags);
  separator->setSizeHint({0, 22});
  auto* separator_box = new QWidget(categories_);
  auto* separator_layout = new QVBoxLayout(separator_box);
  separator_layout->setContentsMargins(10, 10, 10, 10);
  separator_layout->addWidget(divider(Qt::Horizontal));
  categories_->setItemWidget(separator, separator_box);
  add_category("My presets", "My presets", u"user-round");
  add_category("Favorites", "Favorites", u"star");
  categories_->setCurrentRow(0);
  left->addWidget(categories_, 1);
  body->addWidget(navigation);
  body->addWidget(divider(Qt::Vertical));

  auto* scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("artboardPresetList"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setMinimumWidth(260);
  cards_ = new QWidget(scroll);
  card_layout_ = new QVBoxLayout(cards_);
  card_layout_->setAlignment(Qt::AlignTop);
  card_layout_->setContentsMargins(12, 10, 12, 12);
  card_layout_->setSpacing(8);
  scroll->setWidget(cards_);
  body->addWidget(scroll, 4);
  body->addWidget(divider(Qt::Vertical));

  auto* detail_scroll = new QScrollArea(this);
  detail_scroll->setObjectName(QStringLiteral("artboardPresetDetails"));
  detail_scroll->setWidgetResizable(true);
  detail_scroll->setFrameShape(QFrame::NoFrame);
  detail_scroll->setMinimumWidth(380);
  auto* detail = new QWidget(detail_scroll);
  auto* right = new QVBoxLayout(detail);
  right->setContentsMargins(12, 12, 12, 12);
  right->setSpacing(10);
  right->setAlignment(Qt::AlignTop);
  detail_scroll->setWidget(detail);
  body->addWidget(detail_scroll, 5);
  preset_name_ = new QLabel(QStringLiteral("Custom size"), detail);
  preset_name_->setObjectName(QStringLiteral("artboardPresetName"));
  preset_name_->setTextFormat(Qt::PlainText);
  preset_name_->setWordWrap(true);
  right->addWidget(preset_name_);
  preview_ = new ArtboardPresetPreview(detail);
  right->addWidget(preview_);
  fields_ = new ArtboardSettingsFields([this](const core::ArtboardIntent& value) {
    draft_.width = value.width; draft_.height = value.height; draft_.settings = value.settings;
    selected_.clear();
    if (card_buttons_) {
      card_buttons_->setExclusive(false);
      for (auto* button : card_buttons_->buttons()) button->setChecked(false);
      card_buttons_->setExclusive(true);
    }
    preset_name_->setText(QStringLiteral("Custom size"));
    preview_->refresh(draft_); validate_draft();
  }, true, detail, ArtboardSettingsFields::Presentation::preset_dialog);
  right->addWidget(fields_);
  use_units_ = new QCheckBox(QStringLiteral("Use preset units"), detail);
  use_units_->setChecked(true);
  fields_->setUnitOptions(use_units_);
  right->addWidget(divider(Qt::Horizontal));
  auto* background_row = new QHBoxLayout;
  background_row->addWidget(new QLabel(QStringLiteral("Background"), detail));
  background_row->addStretch();
  transparent_ = new QCheckBox(QStringLiteral("Transparent"), detail);
  background_row->addWidget(transparent_);
  right->addLayout(background_row);
  bind_check_default(transparent_, false);
  color_ = new CompactAppearanceColorControl(QStringLiteral("PresetBackground"), false, {
    [this] { color_before_ = draft_.background; return true; },
    [this](core::Color value) { draft_.background = value; color_->setColor(value); preview_->refresh(draft_); },
    [] {},
    [this] { draft_.background = color_before_; color_->setColor(color_before_); preview_->refresh(draft_); },
    {}}, detail, core::Color{255, 255, 255, 255});
  right->addWidget(color_);
  connect(transparent_, &QCheckBox::toggled, this, [this](bool checked) {
    draft_.transparent_background = checked;
    color_->setEnabled(!checked); preview_->refresh(draft_);
  });
  right->addSpacing(6);
  auto* save = new QPushButton(QStringLiteral("Save as custom preset…"), detail);
  save->setAutoDefault(false);
  right->addWidget(save, 0, Qt::AlignRight);
  connect(save, &QPushButton::clicked, this, [this] { save_custom(); });

  error_ = new QLabel(this);
  error_->setWordWrap(true);
  error_->setStyleSheet(QStringLiteral("color:#d8a092;padding:6px 20px;"));
  error_->hide();
  root->addWidget(error_);
  root->addWidget(divider(Qt::Horizontal));
  auto* bottom = new QHBoxLayout;
  bottom->setContentsMargins(16, 8, 16, 8);
  bottom->setSpacing(14);
  root->addLayout(bottom);
  resize_artwork_ = new QCheckBox(QStringLiteral("Resize artwork"), this);
  bottom->addWidget(resize_artwork_);
  bottom->addSpacing(12);
  auto* footer_divider = divider(Qt::Vertical);
  footer_divider->setFixedHeight(38);
  bottom->addWidget(footer_divider);
  bottom->addSpacing(12);
  bottom->addWidget(new QLabel(QStringLiteral("Anchor"), this));
  bottom->addWidget(create_anchors(), 0, Qt::AlignVCenter);
  bottom->addStretch();
  auto* cancel = new QPushButton(QStringLiteral("Cancel"), this);
  cancel->setObjectName(QStringLiteral("artboardPresetCancel"));
  cancel->setIcon(ui_icon(u"x", {18, 18}, "#CCCCCC", devicePixelRatioF()));
  cancel->setIconSize({18, 18});
  cancel->setAutoDefault(false);
  bottom->addWidget(cancel);
  apply_button_ = new QPushButton(QStringLiteral("Apply to artboard"), this);
  apply_button_->setObjectName(QStringLiteral("artboardPresetApply"));
  apply_button_->setIcon(ui_icon(u"check", {18, 18}, "#191A18", devicePixelRatioF()));
  apply_button_->setIconSize({18, 18});
  apply_button_->setDefault(true);
  bottom->addWidget(apply_button_);
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(apply_button_, &QPushButton::clicked, this, [this] {
    if (core::valid_artboard_settings(draft_.settings, draft_.width, draft_.height) &&
        apply_(draft_, anchor_, resize_artwork_->isChecked())) accept();
  });
  connect(search_, &QLineEdit::textChanged, this, [this] { rebuild_cards(); });
  connect(categories_, &QListWidget::currentRowChanged, this, [this] { rebuild_cards(); });
  for (const auto& preset : presets_) {
    if (std::abs(preset.width - board.width) < 1e-6 && std::abs(preset.height - board.height) < 1e-6 &&
        preset_settings_match(preset.settings, board.settings) && preset.background == board.background &&
        preset.transparent == board.transparent_background) {
      selected_ = preset.id; preset_name_->setText(preset.name); break;
    }
  }
  refresh_details();
  rebuild_cards();
  install_scrollbar_hover_cursors(*this);
  search_->setFocus(Qt::OtherFocusReason);
}

ArtboardPresetDialog::~ArtboardPresetDialog() { color_->cancelEditing(); }

QFrame* ArtboardPresetDialog::divider(Qt::Orientation orientation) {
  auto* line = new QFrame(this);
  line->setProperty("artboardDivider", true);
  if (orientation == Qt::Horizontal) line->setFixedHeight(1);
  else line->setFixedWidth(1);
  return line;
}

void ArtboardPresetDialog::add_category(const char* name, const char* category, QStringView symbol) {
  auto icon = ui_icon(symbol, {16, 16}, "#B8BAB4", devicePixelRatioF());
  icon.addPixmap(ui_icon_pixmap(symbol, {16, 16}, "#E8A468", devicePixelRatioF()), QIcon::Selected);
  auto* item = new QListWidgetItem(icon, QString::fromLatin1(name), categories_);
  item->setData(Qt::UserRole, QString::fromLatin1(category));
  item->setSizeHint({0, 30});
}

QWidget* ArtboardPresetDialog::create_anchors() {
  auto* anchors = new QWidget(this);
  anchors->setObjectName(QStringLiteral("artboardResizeAnchor"));
  anchors->setFixedSize(64, 64);
  auto* layout = new QGridLayout(anchors);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(8);
  auto* group = new QButtonGroup(anchors);
  const std::array<const char*, 9> names{"Top left", "Top center", "Top right", "Center left", "Center",
                                       "Center right", "Bottom left", "Bottom center", "Bottom right"};
  for (int i = 0; i < 9; ++i) {
    auto* button = new QToolButton(anchors);
    button->setCheckable(true);
    button->setFixedSize(16, 16);
    bind_attribute_help(button, QStringLiteral("artboard.resize_anchor"), {},
                        QStringLiteral("Resize anchor: ") + QString::fromLatin1(names[i]));
    button->setAccessibleName(QStringLiteral("Resize anchor: ") + QString::fromLatin1(names[i]));
    group->addButton(button, i);
    layout->addWidget(button, i / 3, i % 3);
    if (i == 4) button->setChecked(true);
  }
  connect(group, &QButtonGroup::idClicked, this, [this](int id) { anchor_ = static_cast<core::ResizeAnchor>(id); });
  return anchors;
}

void ArtboardPresetDialog::refresh_details() {
  fields_->refresh(draft_); preview_->refresh(draft_); color_->setColor(draft_.background);
  const QSignalBlocker blocker(transparent_);
  transparent_->setChecked(draft_.transparent_background);
  color_->setEnabled(!draft_.transparent_background);
  validate_draft();
}

void ArtboardPresetDialog::validate_draft() {
  const bool valid = core::valid_artboard_settings(draft_.settings, draft_.width, draft_.height);
  apply_button_->setEnabled(valid);
  error_->setText(valid ? QString{} : QStringLiteral("Margins must fit inside the artboard. Check dimensions and print settings."));
  error_->setVisible(!valid);
}

void ArtboardPresetDialog::rebuild_cards() {
  delete card_buttons_;
  card_buttons_ = new QButtonGroup(cards_);
  while (auto* item = card_layout_->takeAt(0)) {
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  const auto* current = categories_->currentItem();
  const auto category = current ? current->data(Qt::UserRole).toString() : QStringLiteral("All");
  const auto query = search_->text().trimmed();
  const auto favorites = QSettings().value(QStringLiteral("artboard/favorites")).toStringList();
  QString group_name;
  QVBoxLayout* group_layout{};
  int count = 0;
  for (const auto& preset : presets_) {
    if (category == QStringLiteral("Favorites") ? !favorites.contains(preset.id) :
        category != QStringLiteral("All") && category != preset.category) continue;
    if (!(preset.name + " " + preset.group + " " + artboard_preset_dimensions(preset)).contains(query, Qt::CaseInsensitive)) continue;
    if (group_name != preset.group) {
      group_name = preset.group;
      auto* section = new QWidget(cards_);
      auto* section_layout = new QVBoxLayout(section);
      section_layout->setContentsMargins(0, 0, 0, 0);
      section_layout->setSpacing(6);
      auto* heading = new QToolButton(section);
      heading->setProperty("artboardGroup", true);
      heading->setText(group_name == "ISO" ? QStringLiteral("ISO paper") :
                       group_name == "US" ? QStringLiteral("US paper") : group_name);
      heading->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
      heading->setCheckable(true);
      const bool expanded = !collapsed_groups_.contains(group_name);
      heading->setChecked(expanded);
      heading->setIcon(ui_icon(expanded ? u"chevron-down" : u"chevron-right", {18, 18}, "#B8BAB4", devicePixelRatioF()));
      section_layout->addWidget(heading, 0, Qt::AlignLeft);
      auto* group = new QWidget(section);
      group_layout = new QVBoxLayout(group);
      group_layout->setContentsMargins(0, 0, 0, 0);
      group_layout->setSpacing(6);
      group->setVisible(expanded);
      section_layout->addWidget(group);
      connect(heading, &QToolButton::toggled, this, [this, group, heading, name = group_name](bool open) {
        if (open) collapsed_groups_.remove(name); else collapsed_groups_.insert(name);
        group->setVisible(open);
        heading->setIcon(ui_icon(open ? u"chevron-down" : u"chevron-right", {18, 18}, "#B8BAB4", devicePixelRatioF()));
      });
      card_layout_->addWidget(section);
    }
    auto* card = new ArtboardPresetCard(preset, favorites.contains(preset.id), cards_);
    card_buttons_->addButton(card);
    card->setChecked(selected_ == preset.id);
    group_layout->addWidget(card);
    connect(card, &QPushButton::clicked, this, [this, preset] {
      color_->cancelEditing();
      apply_artboard_preset(draft_, preset, use_units_->isChecked());
      selected_ = preset.id;
      preset_name_->setText(preset.name);
      refresh_details();
    });
    connect(card->favoriteButton(), &QToolButton::clicked, this, [this, id = preset.id](bool favorite) {
      QSettings settings;
      auto values = settings.value(QStringLiteral("artboard/favorites")).toStringList();
      values.removeAll(id);
      if (favorite) values.push_back(id);
      settings.setValue(QStringLiteral("artboard/favorites"), values);
      settings.sync();
      if (settings.status() != QSettings::NoError) {
        error_->setText(QStringLiteral("Favorites could not be saved.")); error_->show();
      }
      if (categories_->currentItem()->data(Qt::UserRole).toString() == QStringLiteral("Favorites"))
        rebuild_cards();
    });
    ++count;
  }
  if (!count) card_layout_->addWidget(new QLabel(QStringLiteral("No matching presets"), cards_));
}

void ArtboardPresetDialog::save_custom() {
  if (!core::valid_artboard_settings(draft_.settings, draft_.width, draft_.height)) { validate_draft(); return; }
  const auto name = prompt_text(this, QStringLiteral("Save Artboard Preset"), QStringLiteral("Preset name"),
                                QStringLiteral("My preset"), QStringLiteral("Save"));
  if (!name) return;
  if (!save_custom_artboard_preset(*name, draft_)) {
    error_->setText(QStringLiteral("Could not save preset. Use a name of 1–80 characters; up to 64 custom presets are supported."));
    error_->show(); return;
  }
  presets_ = all_artboard_presets();
  for (int i = 0; i < categories_->count(); ++i)
    if (categories_->item(i)->data(Qt::UserRole).toString() == QStringLiteral("My presets")) categories_->setCurrentRow(i);
  rebuild_cards();
}

}  // namespace vecto::ui::windows
