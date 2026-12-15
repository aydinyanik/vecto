#include "settings_window.hpp"
#include "video_settings_page.hpp"
#include "backup_settings_page.hpp"
#include "automation_settings_page.hpp"
#include "hotkey_settings_page.hpp"
#include "rigging_settings_page.hpp"
#include "theme_settings_page.hpp"

#include "attribute_help.hpp"
#include "file_type_registration.hpp"
#include "product_dialog.hpp"
#include "color_key_preferences.hpp"
#include "interface_preferences.hpp"
#include "object_manager_flow_preferences.hpp"
#include "memory_cache_page.hpp"
#include "node_graph_preferences.hpp"
#include "ui_theme.hpp"
#include "window_header.hpp"

#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

SettingsWindow::SettingsWindow(QWidget* parent, std::function<std::uint64_t()> current_document)
    : QDialog(parent, Qt::Window | Qt::WindowMinMaxButtonsHint) {
  setObjectName(QStringLiteral("SettingsWindow"));
  setWindowTitle(QStringLiteral("Settings — Vecto"));
  setPalette(product_palette());
  setStyleSheet(product_theme());
  resize(920, 680);
  setMinimumSize(560, 360);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(16, 16, 16, 16);
  layout->setSpacing(16);
  auto* body = new QHBoxLayout;
  body->setSpacing(20);
  auto* sections = new QListWidget(this);
  sections_ = sections;
  sections->setObjectName(QStringLiteral("SettingsSections"));
  sections->setAccessibleName(QStringLiteral("Settings sections"));
  sections->setFixedWidth(170);
  sections->addItem(QStringLiteral("Interface"));
  sections->addItem(QStringLiteral("Memory & Cache"));
  sections->setCurrentRow(0);
  body->addWidget(sections);

  auto* pages = new QStackedWidget(this);
  auto* scroll = new QScrollArea(pages);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  auto* page = new QWidget(scroll);
  auto* attributes = new QVBoxLayout(page);
  attributes->setContentsMargins(0, 0, 8, 8);
  attributes->setSpacing(18);
  auto* heading = new QLabel(QStringLiteral("Interface"), page);
  heading->setObjectName(QStringLiteral("SettingsHeading"));
  attributes->addWidget(heading);
  auto* description = new QLabel(QStringLiteral(
      "Adjust the size of text, controls, icons and menus. Use Theme to customize application colors."), page);
  description->setWordWrap(true);
  attributes->addWidget(description);

  auto* flow_row = new QHBoxLayout;
  auto* flow_label = new QLabel(QStringLiteral("Object Manager flow"), page);
  flow_ = new QComboBox(page);
  flow_->setObjectName(QStringLiteral("ObjectManagerFlow"));
  flow_->setAccessibleName(flow_label->text());
  flow_->addItem(QStringLiteral("Top to bottom"), static_cast<int>(HierarchyFlow::top_down));
  flow_->addItem(QStringLiteral("Bottom to top"), static_cast<int>(HierarchyFlow::bottom_up));
  flow_->setCurrentIndex(flow_->findData(static_cast<int>(hierarchy_flow())));
  flow_->setToolTip(QStringLiteral("Changes sibling display order in the Object Manager and Timeline. Artwork and effect stacks keep their order."));
  flow_label->setBuddy(flow_);
  flow_row->addWidget(flow_label);
  flow_row->addWidget(flow_);
  flow_row->addStretch();
  attributes->addLayout(flow_row);

  auto* color_key_row = new QHBoxLayout;
  auto* color_key_label = new QLabel(QStringLiteral("Hold-C color drag"), page);
  color_key_ = new QComboBox(page);
  color_key_->setObjectName(QStringLiteral("ColorKeyDirection"));
  color_key_->setAccessibleName(color_key_label->text());
  color_key_->addItem(QStringLiteral("Up and down"), static_cast<int>(ColorKeyDirection::vertical));
  color_key_->addItem(QStringLiteral("Left and right"), static_cast<int>(ColorKeyDirection::horizontal));
  color_key_->addItem(QStringLiteral("Diagonal (bottom-left to top-right)"), static_cast<int>(ColorKeyDirection::diagonal));
  color_key_->setCurrentIndex(color_key_->findData(static_cast<int>(color_key_direction())));
  bind_attribute_help(color_key_);
  color_key_label->setBuddy(color_key_);
  color_key_row->addWidget(color_key_label);
  color_key_row->addWidget(color_key_);
  color_key_row->addStretch();
  attributes->addLayout(color_key_row);

  auto* row = new QHBoxLayout;
  row->setSpacing(12);
  auto* label = new QLabel(QStringLiteral("UI scale"), page);
  scale_ = new QComboBox(page);
  scale_->setObjectName(QStringLiteral("InterfaceUiScale"));
  scale_->setAccessibleName(label->text());
  scale_->setMinimumWidth(115);
  for (int percent : ui_scale_percentages) {
    scale_->addItem(percent == 100 ? QStringLiteral("100% (Default)") :
        QStringLiteral("%1%").arg(percent), percent);
  }
  scale_->setCurrentIndex(scale_->findData(ui_scale_percent()));
  label->setBuddy(scale_);
  reset_ = new QPushButton(QStringLiteral("Reset"), page);
  reset_->setObjectName(QStringLiteral("ResetInterfaceUiScale"));
  reset_->setToolTip(QStringLiteral("Restore UI scale to 100%"));
  reset_->setAutoDefault(false);
  row->addWidget(label);
  row->addWidget(scale_);
  row->addWidget(reset_);
  row->addStretch();
  attributes->addLayout(row);
  auto* help = new QLabel(QStringLiteral(
      "100% follows your desktop scaling. Choose a lower value for a more compact interface. "
      "For example, 75% with 200% desktop scaling gives approximately 150% overall."), page);
  help->setObjectName(QStringLiteral("SettingsHelp"));
  help->setWordWrap(true);
  attributes->addWidget(help);
#ifdef __linux__
  // KWin fades every Wayland popup with no per-app opt-out; link to its setting.
  const auto desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
  const auto systemsettings = QStandardPaths::findExecutable(QStringLiteral("systemsettings"));
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland")) &&
      desktop.contains(QStringLiteral("KDE"), Qt::CaseInsensitive) && !systemsettings.isEmpty()) {
    auto* fade_row = new QHBoxLayout;
    fade_row->setSpacing(12);
    auto* fade_label = new QLabel(QStringLiteral("Menu animation"), page);
    auto* fade = new QPushButton(QStringLiteral("Open KDE Desktop Effects…"), page);
    fade->setObjectName(QStringLiteral("OpenKdeDesktopEffects"));
    fade->setAccessibleName(QStringLiteral("Open KDE Desktop Effects settings"));
    fade->setToolTip(QStringLiteral("Opens KDE System Settings at Desktop Effects"));
    fade->setAutoDefault(false);
    fade_label->setBuddy(fade);
    fade_row->addWidget(fade_label);
    fade_row->addWidget(fade);
    fade_row->addStretch();
    attributes->addLayout(fade_row);
    auto* fade_help = new QLabel(QStringLiteral(
        "KDE fades menus in. To open Vecto’s menus instantly, turn off “Fading Popups” "
        "under Desktop Effects. This setting applies to all apps."), page);
    fade_help->setObjectName(QStringLiteral("SettingsHelp"));
    fade_help->setWordWrap(true);
    attributes->addWidget(fade_help);
    connect(fade, &QPushButton::clicked, this, [fade_help, systemsettings] {
      if (!QProcess::startDetached(systemsettings, {QStringLiteral("kcm_kwin_effects")}))
        fade_help->setText(QStringLiteral("Could not open KDE System Settings. Open System Settings › "
            "Window Management › Desktop Effects and turn off “Fading Popups”."));
    });
  }
#endif
  if (file_type_registration_available()) {
    // Zip copies only; the Store package declares the .vecto file type itself.
    auto* files_row = new QHBoxLayout;
    files_row->setSpacing(12);
    auto* files_label = new QLabel(QStringLiteral("Windows Explorer"), page);
    auto* register_files = new QPushButton(QStringLiteral("Open .vecto Files with This Copy"), page);
    register_files->setObjectName(QStringLiteral("RegisterVectoFileType"));
    register_files->setAccessibleName(QStringLiteral("Open .vecto files with this copy of Vecto"));
    register_files->setAutoDefault(false);
    bind_attribute_help(register_files);
    files_label->setBuddy(register_files);
    files_row->addWidget(files_label);
    files_row->addWidget(register_files);
    files_row->addStretch();
    attributes->addLayout(files_row);
    auto* files_help = new QLabel(page);
    files_help->setObjectName(QStringLiteral("SettingsHelp"));
    files_help->setWordWrap(true);
    attributes->addWidget(files_help);
    const auto describe = [files_help] {
      files_help->setText(file_type_registered_here()
          ? QStringLiteral("Double-clicked .vecto files open in this copy of Vecto, and Explorer shows "
                           "the thumbnail each file got when it was last saved.")
          : QStringLiteral("Explorer does not open .vecto files with this copy yet. Press the button to open "
                           "them here and to show their saved thumbnails in Explorer."));
    };
    describe();
    connect(register_files, &QPushButton::clicked, this, [this, describe] {
      if (const auto error = register_file_type(); !error.isEmpty())
        show_message(this, DialogTone::warning, QStringLiteral("Windows Explorer"), error);
      describe();
    });
  }
  attributes->addStretch();
  scroll->setWidget(page);
  pages->addWidget(scroll);
  auto* cache_scroll = new QScrollArea(pages);
  cache_scroll->setFrameShape(QFrame::NoFrame); cache_scroll->setWidgetResizable(true);
  cache_ = new MemoryCachePage(cache_scroll, std::move(current_document)); cache_scroll->setWidget(cache_); pages->addWidget(cache_scroll);
  sections->addItem(QStringLiteral("Video"));
  auto* video_scroll = new QScrollArea(pages);
  video_scroll->setFrameShape(QFrame::NoFrame); video_scroll->setWidgetResizable(true);
  video_ = new VideoSettingsPage(video_scroll); video_scroll->setWidget(video_); pages->addWidget(video_scroll);
  sections->addItem(QStringLiteral("Auto-save & Backups"));
  auto* backup_scroll = new QScrollArea(pages);
  backup_scroll->setFrameShape(QFrame::NoFrame); backup_scroll->setWidgetResizable(true);
  backups_ = new BackupSettingsPage(backup_scroll); backup_scroll->setWidget(backups_); pages->addWidget(backup_scroll);
  sections->addItem(QStringLiteral("Python & MCP"));
  auto* automation_scroll = new QScrollArea(pages);
  automation_scroll->setFrameShape(QFrame::NoFrame); automation_scroll->setWidgetResizable(true);
  automation_ = new AutomationSettingsPage(automation_scroll); automation_scroll->setWidget(automation_); pages->addWidget(automation_scroll);
  sections->addItem(QStringLiteral("Node Graphs"));
  auto* graphs_scroll = new QScrollArea(pages);
  graphs_scroll->setFrameShape(QFrame::NoFrame);
  graphs_scroll->setWidgetResizable(true);
  auto* graphs_page = new QWidget(graphs_scroll);
  auto* graphs = new QVBoxLayout(graphs_page);
  graphs->setContentsMargins(0, 0, 0, 0);
  graphs->setSpacing(12);
  auto* graphs_heading = new QLabel(QStringLiteral("Node Graphs"), graphs_page);
  graphs_heading->setObjectName(QStringLiteral("SettingsHeading"));
  graphs->addWidget(graphs_heading);
  auto* node_settings_row = new QHBoxLayout;
  auto* node_settings_label = new QLabel(QStringLiteral("Node settings"), graphs_page);
  node_settings_ = new QComboBox(graphs_page);
  node_settings_->setObjectName(QStringLiteral("NodeSettingsDisplay"));
  node_settings_->setAccessibleName(node_settings_label->text());
  node_settings_->addItem(QStringLiteral("In Attributes"), static_cast<int>(NodeSettingsDisplay::in_attributes));
  node_settings_->addItem(QStringLiteral("On nodes"), static_cast<int>(NodeSettingsDisplay::on_nodes));
  node_settings_->setCurrentIndex(node_settings_->findData(static_cast<int>(node_settings_display())));
  bind_attribute_help(node_settings_);
  node_settings_label->setBuddy(node_settings_);
  node_settings_row->addWidget(node_settings_label);
  node_settings_row->addWidget(node_settings_);
  node_settings_row->addStretch();
  graphs->addLayout(node_settings_row);
  graphs->addStretch();
  graphs_scroll->setWidget(graphs_page);
  pages->addWidget(graphs_scroll);
  sections->addItem(QStringLiteral("Hotkeys"));
  hotkeys_ = new HotkeySettingsPage(pages); pages->addWidget(hotkeys_);
  sections->addItem(QStringLiteral("Rigging"));
  auto* rigging_scroll = new QScrollArea(pages);
  rigging_scroll->setFrameShape(QFrame::NoFrame);
  rigging_scroll->setWidgetResizable(true);
  rigging_ = new RiggingSettingsPage(rigging_scroll);
  rigging_scroll->setWidget(rigging_);
  pages->addWidget(rigging_scroll);
  sections->insertItem(1, QStringLiteral("Theme"));
  auto* theme_scroll = new QScrollArea(pages);
  theme_scroll->setFrameShape(QFrame::NoFrame); theme_scroll->setWidgetResizable(true);
  theme_scroll->setWidget(new ThemeSettingsPage(theme_scroll)); pages->insertWidget(1, theme_scroll);
  body->addWidget(pages, 1);
  layout->addLayout(body, 1);

  auto* footer = new QHBoxLayout;
  status_ = new QLabel(QStringLiteral("Changes take effect when applied. No restart needed."), this);
  status_->setObjectName(QStringLiteral("SettingsStatus"));
  status_->setWordWrap(true);
  status_->setMinimumWidth(0);
  footer->addWidget(status_, 1);
  auto* buttons = new QDialogButtonBox(
      QDialogButtonBox::Save | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
  for (auto* button : buttons->buttons()) button->setIcon({});
  apply_ = buttons->button(QDialogButtonBox::Apply);
  apply_->setObjectName(QStringLiteral("ApplySettings"));
  apply_->setAutoDefault(false);
  auto* save = buttons->button(QDialogButtonBox::Save);
  save->setObjectName(QStringLiteral("SaveSettings"));
  save->setDefault(true);
  auto* cancel = buttons->button(QDialogButtonBox::Cancel);
  cancel->setObjectName(QStringLiteral("CancelSettings"));
  footer->addWidget(buttons);
  layout->addLayout(footer);

  connect(sections, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
  connect(scale_, &QComboBox::currentIndexChanged, this, [this] { update_actions(); });
  connect(flow_, &QComboBox::currentIndexChanged, this, [this] { update_actions(); });
  connect(color_key_, &QComboBox::currentIndexChanged, this, [this] { update_actions(); });
  connect(node_settings_, &QComboBox::currentIndexChanged, this, [this] { update_actions(); });
  connect(reset_, &QPushButton::clicked, this, [this] { scale_->setCurrentIndex(scale_->findData(100)); });
  connect(apply_, &QPushButton::clicked, this, [this] { apply_changes(); });
  connect(buttons, &QDialogButtonBox::accepted, this, [this] { apply_changes(true); });
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  setTabOrder(sections, flow_);
  setTabOrder(flow_, color_key_);
  setTabOrder(color_key_, scale_);
  setTabOrder(scale_, reset_);
  setTabOrder(reset_, save);
  setTabOrder(save, cancel);
  setTabOrder(cancel, apply_);
  scale_->setFocus();
  install_scrollbar_hover_cursors(*this);
  install_title_bar(*this, QStringLiteral("Settings"));
  cache_->changed = [this] { update_actions(); };
  video_->changed = [this] { update_actions(); };
  backups_->changed = [this] { update_actions(); };
  automation_->changed = [this] { update_actions(); };
  hotkeys_->changed = [this] { update_actions(); };
  rigging_->changed = [this] { update_actions(); };
  update_actions();
}

void SettingsWindow::apply_changes(bool close) {
  if (applying_) return;
  applying_ = true; apply_->setEnabled(false);
  status_->setText(QStringLiteral("Validating and applying settings…"));
  cache_->apply([this, close](QString error) {
    applying_ = false;
    if (error.isEmpty() && video_->dirty()) error = video_->apply();
    if (error.isEmpty()) error = backups_->apply();
    if (error.isEmpty()) error = automation_->apply();
    if (error.isEmpty()) error = hotkeys_->apply();
    if (error.isEmpty()) error = rigging_->apply();
    if (error.isEmpty() && !set_ui_scale_percent(scale_->currentData().toInt()))
      error = QStringLiteral("Could not save settings. Check that your settings folder is writable.");
    if (error.isEmpty() && !object_manager_flow_preferences().set_flow(static_cast<HierarchyFlow>(flow_->currentData().toInt())))
      error = QStringLiteral("Could not save Object Manager flow. Check that your settings folder is writable.");
    if (error.isEmpty() && !set_color_key_direction(static_cast<ColorKeyDirection>(color_key_->currentData().toInt())))
      error = QStringLiteral("Could not save the hold-C color drag. Check that your settings folder is writable.");
    if (error.isEmpty() && !node_graph_preferences().set_settings_display(
                               static_cast<NodeSettingsDisplay>(node_settings_->currentData().toInt())))
      error = QStringLiteral("Could not save the node settings display. Check that your settings folder is writable.");
    update_actions();
    status_->setText(error.isEmpty() ? QStringLiteral("Settings applied and saved. No restart needed.") : error);
    if (close && error.isEmpty()) accept();
  });
}

void SettingsWindow::update_actions() {
  const int percent = scale_->currentData().toInt();
  apply_->setEnabled(!applying_ && (percent != ui_scale_percent() ||
      flow_->currentData().toInt() != static_cast<int>(hierarchy_flow()) ||
      color_key_->currentData().toInt() != static_cast<int>(color_key_direction()) ||
      node_settings_->currentData().toInt() != static_cast<int>(node_settings_display()) ||
      cache_->dirty() || video_->dirty() || backups_->dirty() || automation_->dirty() ||
      hotkeys_->dirty() || rigging_->dirty()));
  reset_->setEnabled(percent != 100);
  status_->setText(QStringLiteral("Changes take effect when applied. No restart needed."));
}

bool SettingsWindow::select_section(const QString& title) {
  const auto found = sections_->findItems(title, Qt::MatchExactly);
  if (found.isEmpty()) return false;
  sections_->setCurrentItem(found.front());
  return true;
}

void open_rigging_settings(QWidget* parent) {
  // The window Edit › Settings… opened, when it is open; otherwise a new one.
  SettingsWindow* window{};
  for (auto* widget : QApplication::topLevelWidgets())
    if (auto* open = dynamic_cast<SettingsWindow*>(widget); open && open->isVisible()) window = open;
  if (!window) {
    window = new SettingsWindow(parent ? parent->window() : nullptr);
    window->setAttribute(Qt::WA_DeleteOnClose);
  }
  window->select_section(QStringLiteral("Rigging"));
  window->show();
  window->raise();
  window->activateWindow();
}

}  // namespace vecto::ui::windows
