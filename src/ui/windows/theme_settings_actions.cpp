#include "theme_settings_page.hpp"
#include "color_picker_widgets.hpp"
#include "file_browser_dialog.hpp"
#include "product_dialog.hpp"
#include "ui_theme.hpp"
#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtCore/QUuid>
#include <QtGui/QUndoStack>
#include <QtGui/QScreen>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {

ThemeSettingsPage::~ThemeSettingsPage() {
  if (picker_) picker_->cancelEditing();
  finish_color_edit();
}

QString ThemeSettingsPage::unique_name(QString name) const {
  const auto base = name.left(70);
  name = base;
  const auto exists = [&](const CustomUiTheme& entry) { return entry.name.compare(name, Qt::CaseInsensitive) == 0; };
  for (int suffix = 2; std::any_of(saved_.cbegin(), saved_.cend(), exists) ||
      std::any_of(drafts_.cbegin(), drafts_.cend(), exists); ++suffix)
    name = base + QStringLiteral(" %1").arg(suffix);
  return name;
}

bool ThemeSettingsPage::persist() {
  if (builtin_) return true;
  const auto found = std::find_if(saved_.begin(), saved_.end(), [&](const auto& entry) { return entry.id == value_.id; });
  if (found == saved_.end()) {
    for (auto& draft : drafts_) if (draft.id == value_.id) { draft = value_; return true; }
    drafts_.append(value_); return true;
  }
  *found = value_;
  if (!save_custom_ui_themes(saved_) || (ui_theme() == UiTheme::Custom &&
      active_custom_ui_theme().id == value_.id && !set_custom_ui_theme(value_))) {
    show_message(this, DialogTone::error, QStringLiteral("Theme"), QStringLiteral("Could not save the theme. Check that your settings folder is writable."));
    return false;
  }
  return true;
}

void ThemeSettingsPage::select_theme() {
  const auto selected = presets_->currentData(Qt::UserRole + 1).toString();
  if (picker_) picker_->cancelEditing();
  finish_color_edit();
  for (const auto& option : ui_themes) if (selected == QLatin1String(option.id)) {
    value_ = {selected, QString::fromLatin1(option.name), option.theme, builtin_theme_palette(option.theme)};
    builtin_ = true; history_->clear(); refresh(); return;
  }
  const auto found = std::find_if(saved_.cbegin(), saved_.cend(), [&](const auto& entry) { return entry.id == selected; });
  if (found != saved_.cend()) value_ = *found;
  else {
    const auto draft = std::find_if(drafts_.cbegin(), drafts_.cend(), [&](const auto& entry) { return entry.id == selected; });
    if (draft == drafts_.cend()) return;
    value_ = *draft;
  }
  builtin_ = false; history_->clear(); refresh();
}

void ThemeSettingsPage::apply_theme() {
  finish_color_edit();
  if (builtin_) {
    if (!set_ui_theme(value_.base)) { show_message(this, DialogTone::error, QStringLiteral("Theme"), QStringLiteral("Could not activate this theme.")); return; }
  } else {
    if (std::none_of(saved_.cbegin(), saved_.cend(), [&](const auto& entry) { return entry.id == value_.id; })) saved_.append(value_);
    if (!save_custom_ui_themes(saved_) || !set_custom_ui_theme(value_)) {
      show_message(this, DialogTone::error, QStringLiteral("Theme"), QStringLiteral("Could not save and activate this theme.")); return;
    }
    drafts_.removeIf([&](const auto& draft) { return draft.id == value_.id; });
  }
  refresh();
}

void ThemeSettingsPage::rename_theme() {
  finish_color_edit();
  if (!rename_popup_) {
    rename_popup_ = new QDialog(this, Qt::Popup);
    rename_popup_->setObjectName(QStringLiteral("ThemeRenamePopover"));
    rename_popup_->setWindowTitle(QStringLiteral("Rename theme"));
    set_themed_style_sheet(*rename_popup_, QStringLiteral("QDialog#ThemeRenamePopover{background:#20211E;border:1px solid #41433D;border-radius:6px;}"));
    auto* layout = new QVBoxLayout(rename_popup_); layout->setContentsMargins(10, 10, 10, 10); layout->setSpacing(8);
    rename_name_ = new QLineEdit(rename_popup_); rename_name_->setObjectName(QStringLiteral("ThemeName"));
    rename_name_->setAccessibleName(QStringLiteral("Theme name")); rename_name_->setMaxLength(80); layout->addWidget(rename_name_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, rename_popup_);
    auto* accept = buttons->button(QDialogButtonBox::Ok); accept->setText(QStringLiteral("Accept"));
    accept->setObjectName(QStringLiteral("AcceptThemeRename")); accept->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setObjectName(QStringLiteral("CancelThemeRename"));
    layout->addWidget(buttons);
    connect(rename_name_, &QLineEdit::textChanged, accept, [accept](const QString& text) { accept->setEnabled(!text.trimmed().isEmpty()); });
    connect(buttons, &QDialogButtonBox::accepted, rename_popup_, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, rename_popup_, &QDialog::reject);
    connect(rename_popup_, &QDialog::accepted, this, [this] {
      const auto name = rename_name_->text().trimmed();
      if (!name.isEmpty() && name != value_.name)
        change(QStringLiteral("Rename theme"), [&](CustomUiTheme& theme) { theme.name = name; });
    });
    rename_popup_->setMinimumWidth(260);
  }
  rename_name_->setText(value_.name); rename_popup_->adjustSize();
  auto point = rename_->mapToGlobal(QPoint(0, rename_->height() + 4));
  const auto area = rename_->screen()->availableGeometry();
  point.setX(std::clamp(point.x(), area.left(), std::max(area.left(), area.right() - rename_popup_->width() + 1)));
  point.setY(std::clamp(point.y(), area.top(), std::max(area.top(), area.bottom() - rename_popup_->height() + 1)));
  rename_popup_->move(point); rename_popup_->show(); rename_popup_->raise();
  rename_name_->setFocus(Qt::PopupFocusReason); rename_name_->selectAll();
}

void ThemeSettingsPage::duplicate_theme() {
  finish_color_edit();
  value_.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  value_.name = unique_name(value_.name + QStringLiteral(" copy"));
  builtin_ = false; drafts_.append(value_); history_->clear(); refresh(); rename_->setFocus();
}

void ThemeSettingsPage::delete_theme() {
  if (builtin_) return;
  if (picker_) picker_->cancelEditing();
  finish_color_edit();
  const bool active = ui_theme() == UiTheme::Custom && active_custom_ui_theme().id == value_.id;
  auto next = saved_;
  next.removeIf([&](const auto& entry) { return entry.id == value_.id; });
  if (!save_custom_ui_themes(next) || (active && !set_ui_theme(value_.base))) {
    show_message(this, DialogTone::error, QStringLiteral("Theme"), QStringLiteral("Could not delete this theme.")); return;
  }
  saved_ = std::move(next);
  drafts_.removeIf([&](const auto& draft) { return draft.id == value_.id; });
  const auto& option = ui_theme_option(value_.base);
  value_ = {QString::fromLatin1(option.id), QString::fromLatin1(option.name), option.theme, builtin_theme_palette(option.theme)};
  builtin_ = true; history_->clear(); refresh();
}

void ThemeSettingsPage::import_theme() {
  finish_color_edit();
  const auto path = run_file_browser(this, {FileBrowserMode::open, QStringLiteral("Import Theme"),
      QStringLiteral("Vecto Themes (*.vecto-theme.json);;JSON (*.json)"), {}, {}});
  if (path.isEmpty()) return;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) { show_message(this, DialogTone::error, QStringLiteral("Import Theme"), file.errorString()); return; }
  QString error;
  auto theme = decode_ui_theme(file.read(65537), error);
  if (!theme) { show_message(this, DialogTone::error, QStringLiteral("Import Theme"), error); return; }
  // Import always owns a fresh identity: files cannot replace a built-in or an existing preset.
  theme->id = QUuid::createUuid().toString(QUuid::WithoutBraces); theme->name = unique_name(theme->name);
  auto next = saved_; next.append(*theme);
  if (!save_custom_ui_themes(next)) { show_message(this, DialogTone::error, QStringLiteral("Import Theme"), QStringLiteral("Could not save the imported theme.")); return; }
  saved_ = std::move(next); value_ = *theme; builtin_ = false; history_->clear(); refresh();
}

void ThemeSettingsPage::export_theme() {
  finish_color_edit();
  auto filename = value_.name; filename.replace(QRegularExpression(QStringLiteral("[^\\w .-]")), QStringLiteral("_"));
  const auto path = run_file_browser(this, {FileBrowserMode::save, QStringLiteral("Export Theme"),
      QStringLiteral("Vecto Themes (*.vecto-theme.json);;JSON (*.json)"), {}, filename + QStringLiteral(".vecto-theme.json")});
  if (path.isEmpty()) return;
  QSaveFile file(path); const auto bytes = encode_ui_theme(value_);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
    show_message(this, DialogTone::error, QStringLiteral("Export Theme"), QStringLiteral("Could not export this theme: ") + file.errorString()); return;
  }
}

void ThemeSettingsPage::open_picker() {
  finish_color_edit();
  if (!picker_) picker_ = new ColorPickerPopover({}, this);
  ColorPickerPopover::Callbacks callbacks;
  callbacks.begin = [] { return true; };
  callbacks.preview = [this](core::Color color) { preview_color(QColor::fromRgbF(float(color.red), float(color.green), float(color.blue))); };
  callbacks.commit = [this] { finish_color_edit(); };
  callbacks.cancel = [this] { cancel_color_edit(); };
  const auto color = value_.palette.colors[static_cast<std::size_t>(role_)];
  picker_->showBelow(*swatch_, {color.red(), color.green(), color.blue(), 255}, std::move(callbacks),
                    QString::fromLatin1(theme_color_roles[static_cast<std::size_t>(role_)].name));
  picker_->exposureEditor()->setEnabled(false);
  const auto editors = picker_->colorEditors(); editors[3]->setEnabled(false); editors[7]->setEnabled(false);
}
}  // namespace vecto::ui::windows
