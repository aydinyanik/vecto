#include "theme_settings_page.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "color_picker_widgets.hpp"
#include "theme_preview.hpp"
#include "ui_theme.hpp"
#include "ui_icons.hpp"
#include "../numeric_field.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QUuid>
#include <QtGui/QPainter>
#include <QtGui/QRegularExpressionValidator>
#include <QtGui/QShortcut>
#include <QtGui/QUndoStack>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
class ThemeEdit final : public QUndoCommand {
 public:
  ThemeEdit(QString label, CustomUiTheme before, CustomUiTheme after,
            std::function<void(const CustomUiTheme&)> apply)
      : QUndoCommand(std::move(label)), before_(std::move(before)), after_(std::move(after)), apply_(std::move(apply)) {}
  void undo() override { apply_(before_); }
  void redo() override { apply_(after_); }
 private:
  CustomUiTheme before_, after_;
  std::function<void(const CustomUiTheme&)> apply_;
};
QIcon swatch_icon(QColor color) {
  QPixmap image(24, 24); image.fill(Qt::transparent);
  QPainter painter(&image); painter.setPen(Qt::NoPen); painter.setBrush(color);
  const qreal radius = ui_corner_radius(4);
  painter.drawRoundedRect(QRectF(1, 1, 22, 22), radius, radius); return QIcon(image);
}
}  // namespace

ThemeSettingsPage::ThemeSettingsPage(QWidget* parent) : QWidget(parent), saved_(load_custom_ui_themes()) {
  setObjectName(QStringLiteral("ThemeSettingsPage"));
  history_ = new QUndoStack(this); history_->setUndoLimit(100);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(8);
  auto* heading = new QLabel(QStringLiteral("Theme"), this); heading->setObjectName(QStringLiteral("SettingsHeading")); layout->addWidget(heading);
  auto* toolbar = new QHBoxLayout; toolbar->setSpacing(8);
  presets_ = new QComboBox(this); presets_->setObjectName(QStringLiteral("InterfaceTheme"));
  bind_attribute_help(presets_, QStringLiteral("interface.theme.preset"));
  presets_->setAccessibleName(QStringLiteral("Theme preset")); presets_->setMinimumContentsLength(14);
  presets_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); toolbar->addWidget(presets_, 1);
  const auto group = [&](const char* name) {
    auto* frame = new QFrame(this); frame->setObjectName(QLatin1String(name));
    frame->setProperty("themeActionGroup", true);
    set_themed_style_sheet(*frame, QStringLiteral("QFrame[themeActionGroup='true']{background:#191A18;border:1px solid #3A3A3A;border-radius:6px;}"));
    auto* row = new QHBoxLayout(frame); row->setContentsMargins(1, 1, 1, 1); row->setSpacing(0);
    toolbar->addWidget(frame); return row;
  };
  const auto button = [&](QHBoxLayout* row, QStringView icon, const QString& title, const char* name) {
    auto* item = new QPushButton(this); item->setObjectName(QLatin1String(name)); item->setAutoDefault(false);
    set_icon_button(item, icon, title, {18, 18}); item->setFixedSize(30, 32);
    row->addWidget(item); return item;
  };
  auto* editing = group("ThemePresetActions");
  apply_ = button(editing, u"check", QStringLiteral("Apply — make this the current theme"), "ApplyTheme");
  rename_ = button(editing, u"pencil", QStringLiteral("Rename theme"), "RenameTheme");
  auto* duplicate = button(editing, u"copy", QStringLiteral("Duplicate theme"), "DuplicateTheme");
  delete_ = button(editing, u"trash-2", QStringLiteral("Delete theme"), "DeleteTheme");
  auto* files = group("ThemeFileActions");
  auto* import = button(files, u"folder-open", QStringLiteral("Import theme"), "ImportTheme");
  auto* export_button = button(files, u"save", QStringLiteral("Export theme"), "ExportTheme");
  auto* history = group("ThemeHistoryActions");
  undo_ = button(history, u"undo-2", QStringLiteral("Undo theme edit (Ctrl+Z)"), "UndoTheme");
  redo_ = button(history, u"redo-2", QStringLiteral("Redo theme edit (Ctrl+Shift+Z)"), "RedoTheme");
  borderless_ = new QCheckBox(QStringLiteral("Borderless"), this); borderless_->setObjectName(QStringLiteral("ThemeBorderless"));
  borderless_->setToolTip(QStringLiteral("Hide decorative outlines on controls")); toolbar->addWidget(borderless_);
  auto* rounding = new NumericField(QStringLiteral("Rounding"), 100, this);
  rounding_ = rounding->editor();
  rounding_->setObjectName(QStringLiteral("ThemeRounding"));
  rounding_->setAccessibleName(QStringLiteral("Theme corner rounding"));
  rounding_->setRange(min_rounding_percent, max_rounding_percent);
  rounding_->setDecimals(0);
  rounding_->setSuffix(QStringLiteral("%"));
  bind_attribute_help(rounding, QStringLiteral("interface.theme.rounding"));
  bind_attribute_help(rounding_, QStringLiteral("interface.theme.rounding"));
  toolbar->addWidget(rounding);
  layout->addLayout(toolbar);
  auto* split = new QSplitter(this); split->setChildrenCollapsible(false);
  auto* editor = new QWidget(split); auto* fields = new QVBoxLayout(editor); fields->setContentsMargins(0, 0, 0, 0);
  roles_ = new QListWidget(editor); roles_->setObjectName(QStringLiteral("ThemeColorRoles"));
  roles_->setAccessibleName(QStringLiteral("Theme color roles")); roles_->setMinimumWidth(180);
  for (const auto& role : theme_color_roles) {
    auto* item = new QListWidgetItem(QString::fromLatin1(role.name), roles_);
    item->setToolTip(QLatin1String(role.id) == QLatin1String("gutter")
        ? attribute_tooltip(QStringLiteral("interface.theme.gutter"))
        : QStringLiteral("%1 · %2").arg(QLatin1String(role.group), QLatin1String(role.name)));
  }
  fields->addWidget(roles_, 1);
  auto* color_row = new QHBoxLayout;
  swatch_ = new QPushButton(QStringLiteral("Color…"), editor); swatch_->setAutoDefault(false); swatch_->setObjectName(QStringLiteral("ThemeColorPicker"));
  swatch_->setToolTip(QStringLiteral("Edit this interface color using Vecto’s color picker")); color_row->addWidget(swatch_);
  hex_ = new QLineEdit(editor); hex_->setObjectName(QStringLiteral("ThemeColorHex")); hex_->setAccessibleName(QStringLiteral("Theme color hex"));
  hex_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("#[0-9a-fA-F]{6}")), hex_));
  color_row->addWidget(hex_); fields->addLayout(color_row);
  auto* channels = new QHBoxLayout; channels->setSpacing(4);
  const std::array labels{QStringLiteral("R"), QStringLiteral("G"), QStringLiteral("B")};
  for (std::size_t i = 0; i < rgb_.size(); ++i) {
    auto* field = new NumericField(labels[i], 0, editor); rgb_[i] = field->editor();
    rgb_[i]->setObjectName(QStringLiteral("ThemeColor%1").arg(labels[i])); rgb_[i]->setRange(0, 255); rgb_[i]->setDecimals(0);
    channels->addWidget(field);
    connect(rgb_[i], &QDoubleSpinBox::valueChanged, this, [this] {
      if (refreshing_) return;
      preview_color(QColor(int(rgb_[0]->value()), int(rgb_[1]->value()), int(rgb_[2]->value())));
    });
    connect(rgb_[i], &QDoubleSpinBox::editingFinished, this, [this] { finish_color_edit(); });
  }
  fields->addLayout(channels);
  auto* reset_row = new QHBoxLayout;
  auto* reset_color = new QPushButton(QStringLiteral("Reset color"), editor);
  auto* reset_all = new QPushButton(QStringLiteral("Reset palette"), editor);
  for (auto* item : {reset_color, reset_all}) { item->setAutoDefault(false); reset_row->addWidget(item); }
  fields->addLayout(reset_row);
  preview_ = new ThemePreview(split);
  split->addWidget(editor); split->addWidget(preview_); split->setStretchFactor(0, 2); split->setStretchFactor(1, 3);
  layout->addWidget(split, 1);
  connect(presets_, &QComboBox::currentIndexChanged, this, [this] { if (!refreshing_) select_theme(); });
  connect(roles_, &QListWidget::currentRowChanged, this, [this](int row) { if (!refreshing_) select_role(row); });
  preview_->roleSelected = [this](ThemeColorRole role) { roles_->setCurrentRow(static_cast<int>(role)); };
  connect(apply_, &QPushButton::clicked, this, [this] { apply_theme(); });
  connect(rename_, &QPushButton::clicked, this, [this] { rename_theme(); });
  connect(duplicate, &QPushButton::clicked, this, [this] { duplicate_theme(); });
  connect(delete_, &QPushButton::clicked, this, [this] { delete_theme(); });
  connect(import, &QPushButton::clicked, this, [this] { import_theme(); });
  connect(export_button, &QPushButton::clicked, this, [this] { export_theme(); });
  connect(swatch_, &QPushButton::clicked, this, [this] { open_picker(); });
  connect(borderless_, &QCheckBox::toggled, this, [this](bool value) {
    if (!refreshing_) change(QStringLiteral("Control borders"), [value](CustomUiTheme& theme) { theme.palette.borderless = value; });
  });
  connect(rounding_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (!refreshing_) preview_rounding(static_cast<int>(std::lround(value)));
  });
  connect(rounding_, &QDoubleSpinBox::editingFinished, this, [this] { finish_color_edit(); });
  connect(hex_, &QLineEdit::editingFinished, this, [this] {
    if (hex_->hasAcceptableInput()) preview_color(QColor(hex_->text()));
    finish_color_edit(); refresh_color();
  });
  connect(reset_color, &QPushButton::clicked, this, [this] {
    change(QStringLiteral("Reset color"), [this](CustomUiTheme& theme) {
      theme.palette.colors[static_cast<std::size_t>(role_)] = builtin_theme_palette(theme.base).colors[static_cast<std::size_t>(role_)];
    });
  });
  connect(reset_all, &QPushButton::clicked, this, [this] {
    change(QStringLiteral("Reset palette"), [](CustomUiTheme& theme) { theme.palette = builtin_theme_palette(theme.base); });
  });
  connect(undo_, &QPushButton::clicked, this, [this] { finish_color_edit(); history_->undo(); });
  connect(redo_, &QPushButton::clicked, history_, &QUndoStack::redo);
  connect(history_, &QUndoStack::canUndoChanged, undo_, &QPushButton::setEnabled);
  connect(history_, &QUndoStack::canRedoChanged, redo_, &QPushButton::setEnabled);
  const auto shortcut = [this](const QKeySequence& key, const std::function<void()>& callback) {
    auto* item = new QShortcut(key, this); item->setContext(Qt::WidgetWithChildrenShortcut); connect(item, &QShortcut::activated, this, callback);
  };
  shortcut(QKeySequence::Undo, [this] { finish_color_edit(); history_->undo(); });
  shortcut(QKeySequence::Redo, [this] { finish_color_edit(); history_->redo(); });
  if (ui_theme() == UiTheme::Custom) { value_ = active_custom_ui_theme(); builtin_ = false; }
  else {
    const auto& option = ui_theme_option(ui_theme());
    value_ = {QString::fromLatin1(option.id), QString::fromLatin1(option.name), option.theme, builtin_theme_palette(option.theme)};
  }
  refresh();
}

void ThemeSettingsPage::refresh() {
  refreshing_ = true;
  presets_->clear();
  for (const auto& option : ui_themes) {
    presets_->addItem(QStringLiteral("%1 · Read only").arg(QLatin1String(option.name)), static_cast<int>(option.theme));
    presets_->setItemData(presets_->count() - 1, QStringLiteral("Read only. Editing creates a new unsaved theme."), Qt::ToolTipRole);
    presets_->setItemData(presets_->count() - 1, QString::fromLatin1(option.id), Qt::UserRole + 1);
  }
  for (const auto& theme : saved_) {
    presets_->addItem(theme.name, theme.id); presets_->setItemData(presets_->count() - 1, theme.id, Qt::UserRole + 1);
  }
  for (const auto& draft : drafts_) {
    presets_->addItem(QStringLiteral("%1 · unsaved").arg(draft.name), draft.id);
    presets_->setItemData(presets_->count() - 1, draft.id, Qt::UserRole + 1);
  }
  presets_->setCurrentIndex(presets_->findData(value_.id, Qt::UserRole + 1));
  borderless_->setChecked(value_.palette.borderless);
  rounding_->setValue(value_.palette.rounding);
  delete_->setEnabled(!builtin_); undo_->setEnabled(history_->canUndo()); redo_->setEnabled(history_->canRedo());
  const bool active = builtin_ ? ui_theme() == value_.base : ui_theme() == UiTheme::Custom && active_custom_ui_theme().id == value_.id;
  apply_->setEnabled(!active);
  presets_->setToolTip(builtin_ ? QStringLiteral("Read only. Editing creates a new unsaved theme.") :
      QStringLiteral("Edits save automatically. Apply makes this the current theme; Export saves a theme file."));
  roles_->setCurrentRow(role_);
  for (int i = 0; i < roles_->count(); ++i) roles_->item(i)->setIcon(swatch_icon(value_.palette.colors[static_cast<std::size_t>(i)]));
  refreshing_ = false;
  refresh_color(); refresh_preview();
}

void ThemeSettingsPage::refresh_color() {
  refreshing_ = true;
  const auto help = role_ == static_cast<int>(ThemeColorRole::Gutter)
      ? QStringLiteral("interface.theme.gutter") : QStringLiteral("interface.theme.color");
  bind_attribute_help(hex_, help);
  bind_attribute_help(swatch_, help);
  for (auto* channel : rgb_) bind_attribute_help(channel, help);
  const auto color = value_.palette.colors[static_cast<std::size_t>(role_)];
  hex_->setText(color.name().toUpper()); swatch_->setIcon(swatch_icon(color));
  const std::array channels{color.red(), color.green(), color.blue()};
  for (std::size_t i = 0; i < rgb_.size(); ++i) rgb_[i]->setValue(channels[i]);
  roles_->item(role_)->setIcon(swatch_icon(color));
  refreshing_ = false;
}

void ThemeSettingsPage::refresh_preview() {
  preview_->setTheme(builtin_ ? value_.base : UiTheme::Custom, value_.palette);
  preview_->setRole(static_cast<ThemeColorRole>(role_));
}

void ThemeSettingsPage::select_role(int index) {
  if (index < 0 || index >= static_cast<int>(theme_color_roles.size())) return;
  if (index != role_ && picker_) picker_->cancelEditing();
  finish_color_edit(); role_ = index; refresh_color(); preview_->setRole(static_cast<ThemeColorRole>(role_));
}

void ThemeSettingsPage::make_editable() {
  if (!builtin_) return;
  builtin_ = false;
  value_.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  value_.name = unique_name(value_.name + QStringLiteral(" copy"));
  drafts_.append(value_);
}

void ThemeSettingsPage::restore(const CustomUiTheme& value) {
  value_ = value; builtin_ = false;
  for (auto& draft : drafts_) if (draft.id == value.id) draft = value;
  refresh(); persist();
}

void ThemeSettingsPage::push_edit(const CustomUiTheme& before, const QString& label) {
  if (before == value_) return;
  history_->push(new ThemeEdit(label, before, value_, [this](const CustomUiTheme& value) { restore(value); }));
}

void ThemeSettingsPage::change(const QString& label, const std::function<void(CustomUiTheme&)>& edit) {
  finish_color_edit();
  auto next = value_; edit(next); if (next == value_) return;
  make_editable(); const auto before = value_; edit(value_); push_edit(before, label);
}

void ThemeSettingsPage::begin_color_edit() {
  if (color_start_) return;
  make_editable(); color_start_ = value_;
}

void ThemeSettingsPage::preview_color(QColor color) {
  color.setAlpha(255);
  if (!color.isValid() || color == value_.palette.colors[static_cast<std::size_t>(role_)]) return;
  const bool fork = builtin_;
  begin_color_edit(); value_.palette.colors[static_cast<std::size_t>(role_)] = color;
  for (auto& draft : drafts_) if (draft.id == value_.id) draft = value_;
  if (fork) refresh(); else { refresh_color(); refresh_preview(); }
  persist();
}

// Rounding previews in the theme preview while scrubbing; the workspace
// restyles once when the edit finishes.
void ThemeSettingsPage::preview_rounding(int percent) {
  if (percent == value_.palette.rounding) return;
  const bool fork = builtin_;
  begin_color_edit();
  rounding_pending_ = true;
  value_.palette.rounding = percent;
  for (auto& draft : drafts_) if (draft.id == value_.id) draft = value_;
  if (fork) refresh(); else refresh_preview();
}

void ThemeSettingsPage::finish_color_edit() {
  if (!color_start_) return;
  auto label = QStringLiteral("Change theme color");
  if (rounding_pending_) {
    rounding_pending_ = false;
    label = QStringLiteral("Change theme rounding");
    persist();
  }
  const auto before = *color_start_; color_start_.reset(); push_edit(before, label);
}

void ThemeSettingsPage::cancel_color_edit() {
  if (!color_start_) return;
  rounding_pending_ = false;
  const auto before = *color_start_; color_start_.reset(); restore(before);
}
}  // namespace vecto::ui::windows
