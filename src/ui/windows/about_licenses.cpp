#include "about_licenses.hpp"

#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtGui/QAction>
#include <QtCore/QRegularExpression>
#include <QtGui/QTextDocumentFragment>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <vector>

namespace vecto::ui::windows {
namespace {

const QString kResourceRoot = QStringLiteral(":/vecto/licenses/");

struct Component {
  QString name;
  QString version;
  QString license;
  QString homepage;
  QStringList files;
};

std::vector<Component> load_components() {
  QFile manifest(kResourceRoot + QStringLiteral("third-party.json"));
  if (!manifest.open(QIODevice::ReadOnly)) return {};
  std::vector<Component> components;
  for (const auto& value : QJsonDocument::fromJson(manifest.readAll()).array()) {
    const auto entry = value.toObject();
    Component component{entry.value(u"name").toString(), entry.value(u"version").toString(),
                        entry.value(u"license").toString(), entry.value(u"homepage").toString(), {}};
    for (const auto& file : entry.value(u"files").toArray()) component.files.push_back(file.toString());
    if (!component.name.isEmpty()) components.push_back(std::move(component));
  }
  return components;
}

// Joins hard-wrapped lines into paragraphs so the text wraps to the viewer.
// A line continues the previous one only when that one was long (hard
// wrapped); list items and short lines keep their breaks.
QString reflow(const QString& text) {
  static const QRegularExpression list_item(QStringLiteral(R"(^\s*([-*•]|\(?[0-9A-Za-z]{1,3}[.)])\s)"));
  QString result;
  qsizetype previous = 0;
  for (const auto& raw : text.split(u'\n')) {
    const QString line = QString(raw).replace(u'\r', QString()).trimmed();
    if (line.isEmpty()) {
      if (!result.isEmpty() && !result.endsWith(u"\n\n")) result += result.endsWith(u'\n') ? QStringLiteral("\n") : QStringLiteral("\n\n");
      previous = 0;
      continue;
    }
    if (previous >= 50 && !list_item.match(raw).hasMatch()) {
      result += u' ';
    } else if (!result.isEmpty() && !result.endsWith(u'\n')) {
      result += u'\n';
    }
    result += line;
    previous = raw.trimmed().size();
  }
  return result.trimmed();
}

QString license_text(const Component& component) {
  QString text;
  for (const auto& path : component.files) {
    QFile file(kResourceRoot + path);
    if (!file.open(QIODevice::ReadOnly)) continue;
    if (component.files.size() > 1) {
      if (!text.isEmpty()) text += u"\n\n\n";
      text += QStringLiteral("── %1 ──\n\n").arg(path.section(u'/', -1));
    }
    const QString contents = QString::fromUtf8(file.readAll());
    text += path.endsWith(u".html") ? QTextDocumentFragment::fromHtml(contents).toPlainText().trimmed()
                                    : reflow(contents);
  }
  return text;
}

class LicensesPage final : public QWidget {
 public:
  explicit LicensesPage(QWidget* parent) : QWidget(parent), components_(load_components()) {
    setObjectName(QStringLiteral("aboutLicenses"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(16);

    auto* navigation = new QVBoxLayout;
    navigation->setSpacing(8);
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("aboutLicenseSearch"));
    search_->setPlaceholderText(QStringLiteral("Search components…"));
    search_->setAccessibleName(QStringLiteral("Search open-source components"));
    search_->setClearButtonEnabled(true);
    search_icon_ = search_->addAction(QIcon(), QLineEdit::LeadingPosition);
    navigation->addWidget(search_);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("aboutLicenseList"));
    list_->setAccessibleName(QStringLiteral("Open-source components"));
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFixedWidth(220);
    // Crates linked in two versions show the version to tell them apart.
    for (const auto& component : components_) {
      const auto same_name = std::count_if(components_.begin(), components_.end(),
                                           [&](const Component& other) { return other.name == component.name; });
      auto* item = new QListWidgetItem(
          same_name > 1 ? QStringLiteral("%1 %2").arg(component.name, component.version) : component.name, list_);
      item->setToolTip(item->text());
    }
    navigation->addWidget(list_, 1);
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("aboutMuted"));
    navigation->addWidget(count_);
    row->addLayout(navigation);

    auto* details = new QVBoxLayout;
    details->setSpacing(4);
    name_ = new QLabel(this);
    name_->setObjectName(QStringLiteral("aboutLicenseName"));
    details->addWidget(name_);
    meta_ = new QLabel(this);
    meta_->setObjectName(QStringLiteral("aboutMuted"));
    meta_->setTextFormat(Qt::RichText);
    meta_->setOpenExternalLinks(true);
    meta_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    details->addWidget(meta_);
    details->addSpacing(8);
    text_ = new QPlainTextEdit(this);
    text_->setObjectName(QStringLiteral("aboutLicenseText"));
    text_->setReadOnly(true);
    text_->setAccessibleName(QStringLiteral("License text"));
    details->addWidget(text_, 1);
    row->addLayout(details, 1);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) { show_component(row); });
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) { filter(text); });
    filter({});
    refresh_theme();
    if (!components_.empty()) list_->setCurrentRow(0);
    else {
      name_->setText(QStringLiteral("License information is unavailable in this build."));
      text_->hide();
    }
  }

 protected:
  void changeEvent(QEvent* event) override {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) refresh_theme();
  }

 private:
  void filter(const QString& text) {
    int shown = 0;
    for (int row = 0; row < list_->count(); ++row) {
      const auto& component = components_[static_cast<std::size_t>(row)];
      const bool match = component.name.contains(text, Qt::CaseInsensitive) ||
                         component.license.contains(text, Qt::CaseInsensitive);
      list_->item(row)->setHidden(!match);
      shown += match ? 1 : 0;
    }
    count_->setText(shown == list_->count() ? QStringLiteral("%1 components").arg(shown)
                                            : QStringLiteral("%1 of %2 components").arg(shown).arg(list_->count()));
  }

  void show_component(int row) {
    shown_ = row;
    if (row < 0 || row >= static_cast<int>(components_.size())) return;
    const auto& component = components_[static_cast<std::size_t>(row)];
    name_->setText(component.name);
    refresh_meta();
    text_->setPlainText(license_text(component));
  }

  void refresh_meta() {
    if (shown_ < 0 || shown_ >= static_cast<int>(components_.size())) return;
    const auto& component = components_[static_cast<std::size_t>(shown_)];
    QStringList parts;
    if (!component.version.isEmpty()) parts << QStringLiteral("Version %1").arg(component.version.toHtmlEscaped());
    if (!component.license.isEmpty()) parts << component.license.toHtmlEscaped();
    if (!component.homepage.isEmpty())
      parts << QStringLiteral("<a href=\"%1\" style=\"color:%2;text-decoration:none\">%3</a>")
                   .arg(component.homepage.toHtmlEscaped(), theme_color(QColor("#E8A468")).name(),
                        QString(component.homepage).remove(QStringLiteral("https://")).toHtmlEscaped());
    meta_->setText(parts.join(QStringLiteral(" &nbsp;·&nbsp; ")));
  }

  void refresh_theme() {
    search_icon_->setIcon(ui_icon(u"search", {16, 16}, theme_color(QColor("#A6A8A1")).name().toLatin1(),
                                  devicePixelRatioF()));
    refresh_meta();
  }

  std::vector<Component> components_;
  QLineEdit* search_{};
  QAction* search_icon_{};
  QListWidget* list_{};
  QLabel* count_{};
  QLabel* name_{};
  QLabel* meta_{};
  QPlainTextEdit* text_{};
  int shown_{-1};
};

}  // namespace

QWidget* create_about_licenses(QWidget* parent) { return new LicensesPage(parent); }

}  // namespace vecto::ui::windows
