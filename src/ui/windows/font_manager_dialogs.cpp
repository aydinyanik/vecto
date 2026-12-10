#include "font_manager_window.hpp"
#include "window_header.hpp"
#include "../system_cursor.hpp"
#include "file_browser_dialog.hpp"

#include <QtCore/QFileInfo>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include "product_dialog.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include "product_dialog.hpp"
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <memory>
#include <vector>

namespace vecto::ui::windows {

void FontManagerWindow::show_local_providers() {
  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("fmDialog"));
  dialog.setWindowTitle(QStringLiteral("Folder providers — Font Manager"));
  dialog.setModal(true); dialog.resize(620, 480);
  auto* layout = new QVBoxLayout(&dialog);
  auto* heading = new QLabel(QStringLiteral("<small>LOCAL LIBRARY SOURCES</small><br><span style='font-size:24px;font-family:Georgia'>Folder providers</span>"), &dialog);
  layout->addWidget(heading);
  auto* description = new QLabel(QStringLiteral(
      "Add folders through the Windows picker. Vecto indexes supported standalone TTF and OTF files in each folder and its subfolders. Folder paths remain private to the application service."), &dialog);
  description->setWordWrap(true); layout->addWidget(description);
  auto* count = new QLabel(&dialog); layout->addWidget(count);
  auto* list = new QListWidget(&dialog); list->setAccessibleName(QStringLiteral("Configured folder providers")); layout->addWidget(list, 1);
  auto* actions = new QHBoxLayout;
  auto* add = new QPushButton(QStringLiteral("Add folder"), &dialog); add->setObjectName(QStringLiteral("fmPrimary"));
  auto* rename = new QPushButton(QStringLiteral("Rename"), &dialog);
  auto* remove = new QPushButton(QStringLiteral("Remove"), &dialog);
  auto* close = new QPushButton(QStringLiteral("Close"), &dialog);
  actions->addWidget(add); actions->addStretch(); actions->addWidget(rename);
  actions->addWidget(remove); actions->addWidget(close); layout->addLayout(actions);
  auto providers = service_->local_providers();
  const auto refresh = [&] {
    providers = service_->local_providers(); list->clear();
    for (const auto& provider : providers) {
      auto* item = new QListWidgetItem(provider.label + QStringLiteral("\nIncludes subfolders"), list);
      item->setData(Qt::UserRole, provider.id); item->setSizeHint(QSize(0, 48));
    }
    count->setText(QStringLiteral("%1 of %2 providers").arg(providers.size())
        .arg(application::kMaximumFontManagerLocalProviders));
    add->setEnabled(providers.size() < application::kMaximumFontManagerLocalProviders);
    rename->setEnabled(list->currentRow() >= 0); remove->setEnabled(list->currentRow() >= 0);
  };
  QObject::connect(list, &QListWidget::currentRowChanged, &dialog,
                   [=](int row) { rename->setEnabled(row >= 0); remove->setEnabled(row >= 0); });
  QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
    const QString path = run_file_browser(&dialog,
        {.mode = FileBrowserMode::folder, .title = QStringLiteral("Add font folder provider")});
    if (path.isEmpty()) return;
    const auto entered = prompt_text(&dialog, QStringLiteral("Provider name"), QStringLiteral("Name"),
        QFileInfo(path).fileName(), QStringLiteral("Add"));
    if (!entered) return;
    const QString label = entered->trimmed();
    QString error;
    if (!service_->add_local_provider(path, label, &error))
      show_message(&dialog, DialogTone::warning, QStringLiteral("Folder provider"), error);
    else refresh();
  });
  QObject::connect(rename, &QPushButton::clicked, &dialog, [&] {
    auto* item = list->currentItem(); if (!item) return;
    const auto found = std::ranges::find(providers, item->data(Qt::UserRole).toString(),
                                         &LocalFontProviderInfo::id);
    if (found == providers.end()) return;
    const auto entered = prompt_text(&dialog, QStringLiteral("Rename provider"), QStringLiteral("Provider name"),
        found->label, QStringLiteral("Rename"));
    if (!entered) return;
    const QString label = entered->trimmed();
    QString error;
    if (!service_->rename_local_provider(found->id, label, &error))
      show_message(&dialog, DialogTone::warning, QStringLiteral("Folder provider"), error);
    else refresh();
  });
  QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
    auto* item = list->currentItem(); if (!item) return;
    if (!confirm_action(&dialog, QStringLiteral("Remove folder provider"),
        QStringLiteral("Removing this provider stops indexing its folder. It does not uninstall fonts already installed."),
        QStringLiteral("Remove"), ProductDialog::ButtonRole::destructive)) return;
    QString error;
    if (!service_->remove_local_provider(item->data(Qt::UserRole).toString(), &error))
      show_message(&dialog, DialogTone::warning, QStringLiteral("Folder provider"), error);
    else refresh();
  });
  QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
  install_title_bar(dialog, {}, true);
  refresh(); dialog.exec(); load_catalog(true);
}

void FontManagerWindow::show_installed_fonts() {
  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("fmDialog"));
  dialog.setWindowTitle(QStringLiteral("Installed fonts — Font Manager"));
  dialog.setModal(true); dialog.resize(760, 650);
  auto* layout = new QVBoxLayout(&dialog);
  auto* heading = new QLabel(QStringLiteral("<small>WINDOWS TYPE LIBRARY</small><br><span style='font-size:24px;font-family:Georgia'>Installed fonts</span>"), &dialog);
  layout->addWidget(heading);
  auto* description = new QLabel(QStringLiteral(
      "Review installed faces. Vecto can remove only standalone, current-user fonts that it installed and can still verify."), &dialog);
  description->setWordWrap(true); layout->addWidget(description);
  auto* search = new QLineEdit(&dialog); search->setPlaceholderText(QStringLiteral("Family, style, or full name")); search->setAccessibleName(QStringLiteral("Search installed fonts")); layout->addWidget(search);
  auto* count = new QLabel(&dialog); layout->addWidget(count);
  auto* list = new QListWidget(&dialog); list->setAccessibleName(QStringLiteral("Installed font faces")); layout->addWidget(list, 1);
  auto* actions = new QHBoxLayout;
  auto* uninstall = new QPushButton(QStringLiteral("Uninstall"), &dialog);
  auto* close = new QPushButton(QStringLiteral("Close"), &dialog);
  actions->addWidget(uninstall); actions->addStretch(); actions->addWidget(close); layout->addLayout(actions);
  std::vector<InstalledFontInfo> fonts;
  const auto populate = [&] {
    const QString query = search->text().trimmed(); list->clear(); int shown = 0;
    for (const auto& font : fonts) {
      const QString searchable = font.family + u' ' + font.style + u' ' + font.full_name;
      if (!query.isEmpty() && !searchable.contains(query, Qt::CaseInsensitive)) continue;
      QString text = font.family + QStringLiteral(" — ") + font.style + u'\n' +
          font.source + QStringLiteral(" / ") + font.container;
      if (font.vecto_owned) text += QStringLiteral(" / Vecto-managed");
      if (!font.blocked_reason.isEmpty()) text += u'\n' + font.blocked_reason;
      auto* item = new QListWidgetItem(text, list); item->setData(Qt::UserRole, font.id);
      item->setData(Qt::UserRole + 1, font.uninstallable); item->setSizeHint(QSize(0, 60));
      ++shown;
    }
    count->setText(QStringLiteral("%1 of %2 faces").arg(shown).arg(fonts.size()));
    uninstall->setEnabled(list->currentItem() &&
        list->currentItem()->data(Qt::UserRole + 1).toBool());
  };
  fonts = service_->installed_fonts();
  QObject::connect(search, &QLineEdit::textChanged, &dialog, [&](const QString&) { populate(); });
  QObject::connect(list, &QListWidget::currentItemChanged, &dialog,
      [=](QListWidgetItem* item) { uninstall->setEnabled(item && item->data(Qt::UserRole + 1).toBool()); });
  QObject::connect(uninstall, &QPushButton::clicked, &dialog, [&] {
    auto* item = list->currentItem(); if (!item || !item->data(Qt::UserRole + 1).toBool()) return;
    if (!confirm_action(&dialog, QStringLiteral("Uninstall font"),
        QStringLiteral("This removes the Vecto-managed face from the current Windows user. Applications using it may need to restart."),
        QStringLiteral("Uninstall"), ProductDialog::ButtonRole::destructive)) return;
    QString error;
    if (!service_->uninstall_font(item->data(Qt::UserRole).toString(), &error))
      show_message(&dialog, DialogTone::warning, QStringLiteral("Font was not uninstalled"), error);
    else { fonts = service_->installed_fonts(); populate(); refresh_installed_editor_fonts(); }
  });
  QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
  install_title_bar(dialog, {}, true);
  populate(); search->setFocus(); dialog.exec();
}

void FontManagerWindow::show_google_settings() {
  QDialog dialog(this);
  dialog.setObjectName(QStringLiteral("fmDialog"));
  dialog.setWindowTitle(QStringLiteral("Google Fonts API key — Font Manager"));
  dialog.setModal(true); dialog.resize(520, 350);
  auto* layout = new QVBoxLayout(&dialog);
  layout->addWidget(new QLabel(QStringLiteral("<small>PROVIDER ACCESS</small><br><span style='font-size:24px;font-family:Georgia'>Google Fonts API key</span>"), &dialog));
  auto* description = new QLabel(QStringLiteral(
      "Create a key in Google Cloud, enable the Web Fonts Developer API, then enter the key here. Vecto encrypts it for the current Windows user and never exposes it outside this service."), &dialog);
  description->setWordWrap(true); layout->addWidget(description);
  auto* url = new QLabel(QStringLiteral(
      "<a style='color:#f3a65a;text-decoration:none' href='https://developers.google.com/fonts/docs/developer_api'>"
      "Google Fonts API documentation ↗</a>"), &dialog);
  url->setObjectName(QStringLiteral("fmExternalLink"));
  url->setAccessibleName(QStringLiteral("Open Google Fonts API documentation"));
  url->setTextInteractionFlags(Qt::TextBrowserInteraction);
  url->setOpenExternalLinks(true);
  url->setCursor(system_cursor(Qt::PointingHandCursor));
  layout->addWidget(url);
  const auto status = service_->google_key_status();
  auto* status_label = new QLabel(status.message, &dialog); status_label->setWordWrap(true); layout->addWidget(status_label);
  auto* key = new QLineEdit(&dialog); key->setEchoMode(QLineEdit::Password); key->setMaxLength(512); key->setPlaceholderText(QStringLiteral("Enter a new key")); key->setEnabled(status.source != GoogleKeyStatus::Source::environment); layout->addWidget(key);
  auto* actions = new QDialogButtonBox(&dialog);
  auto* remove = actions->addButton(QStringLiteral("Remove stored key"), QDialogButtonBox::ActionRole);
  auto* save = actions->addButton(QStringLiteral("Save encrypted key"), QDialogButtonBox::AcceptRole); save->setObjectName(QStringLiteral("fmPrimary"));
  auto* close = actions->addButton(QDialogButtonBox::Cancel); layout->addWidget(actions);
  remove->setEnabled(status.source == GoogleKeyStatus::Source::encrypted_store);
  save->setEnabled(status.source != GoogleKeyStatus::Source::environment);
  QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(remove, &QPushButton::clicked, &dialog, [&] { QString error; if (!service_->remove_google_key(&error)) show_message(&dialog, DialogTone::warning, QStringLiteral("Google Fonts settings"), error); else dialog.accept(); });
  QObject::connect(save, &QPushButton::clicked, &dialog, [&] { QString error; if (!service_->set_google_key(key->text(), &error)) show_message(&dialog, DialogTone::warning, QStringLiteral("Google Fonts settings"), error); else dialog.accept(); });
  install_title_bar(dialog, {}, true);
  if (dialog.exec() == QDialog::Accepted) load_catalog(true);
}

}  // namespace vecto::ui::windows
