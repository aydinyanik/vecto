#include "about_dialog.hpp"

#include "about_licenses.hpp"
#include "about_snake.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"
#include "window_header.hpp"

#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QVBoxLayout>

#ifndef VECTO_VERSION
#define VECTO_VERSION "0.0.0"
#endif

namespace vecto::ui::windows {
namespace {

constexpr int kContentWidth = 700;

// Canonical Dark colors; the shared theme adapter translates them.
QString about_theme() {
  return QStringLiteral(
      "QDialog#aboutDialog{border:1px solid #3A3A3A;}"
      "#aboutDialog QWidget{font-size:13px;}"
      "#aboutDialog QLabel{background:transparent;}"
      "#aboutDialog QFrame[aboutDivider='true']{background:#383A36;border:0;}"
      "#aboutDialog QLabel#aboutHeading{font-size:14px;color:#CCCCCC;}"
      "#aboutDialog QLabel#aboutTitle{font-size:22px;font-weight:600;color:#EEEEEE;}"
      "#aboutDialog QLabel#aboutTagline{font-size:13px;color:#A6A8A1;}"
      "#aboutDialog QLabel#aboutVersion{font-size:12px;color:#E8A468;background:#3B3027;"
      "border:1px solid #6A4931;border-radius:10px;padding:2px 10px;}"
      "#aboutDialog QLabel#aboutBody{font-size:13px;color:#C4C6BF;}"
      "#aboutDialog QLabel#aboutMuted{font-size:12px;color:#8F918A;}"
      "#aboutDialog QLabel#aboutSection{font-size:11px;font-weight:600;color:#8F918A;letter-spacing:1px;}"
      "#aboutDialog QLabel#aboutPerson{font-size:18px;color:#EEEEEE;}"
      "#aboutDialog QLabel#aboutLicenseName{font-size:16px;color:#EEEEEE;}"
      "#aboutDialog QTabBar{background:transparent;border:0;}"
      "#aboutDialog QTabBar::tab{background:transparent;color:#8F918A;border:0;"
      "border-bottom:2px solid transparent;padding:8px 2px;margin-right:22px;font-size:13px;}"
      "#aboutDialog QTabBar::tab:hover{color:#CCCCCC;}"
      "#aboutDialog QTabBar::tab:selected{color:#EEEEEE;border-bottom-color:#D48643;}"
      "#aboutDialog QListWidget{background:transparent;border:0;outline:0;}"
      "#aboutDialog QListWidget::item{border:0;border-radius:6px;padding:5px 10px;color:#C4C6BF;}"
      "#aboutDialog QListWidget::item:hover{background:#292B27;}"
      "#aboutDialog QListWidget::item:selected{background:#3B3027;color:#E8A468;}"
      "#aboutDialog QLineEdit#aboutLicenseSearch{padding:6px 6px;}"
      "#aboutDialog QPlainTextEdit#aboutLicenseText{background:#191A18;color:#B8BAB4;font-size:12px;"
      "border:1px solid #383A36;border-radius:6px;padding:8px;}"
      "#aboutDialog QPushButton#aboutClose{background:#D48643;color:#191A18;border:1px solid #D48643;"
      "border-radius:6px;padding:7px 26px;font-weight:600;}"
      "#aboutDialog QPushButton#aboutClose:hover,#aboutDialog QPushButton#aboutClose:focus{"
      "background:#E09A5D;border-color:#E09A5D;}"
      "#aboutDialog QPushButton#aboutClose:pressed{background:#A86E3C;}");
}

QFrame* divider(QWidget* parent) {
  auto* line = new QFrame(parent);
  line->setProperty("aboutDivider", true);
  line->setFixedHeight(1);
  return line;
}

QLabel* label(const QString& text, const char* name, QWidget* parent) {
  auto* result = new QLabel(text, parent);
  result->setObjectName(QString::fromLatin1(name));
  return result;
}

QWidget* overview_page(QWidget* parent) {
  auto* text = label(QStringLiteral(
      "<p style=\"line-height:145%\">Vecto is a non-destructive vector design and motion application. "
      "Shapes, generators, modifiers, fields, effects and animation all live in one hierarchy, so you "
      "arrange a scene the way you think about it and every result stays editable. Nothing is baked "
      "until you export.</p>"
      "<p style=\"line-height:145%\">Draw with precise pen and shape tools and live Booleans, repeat and "
      "scatter artwork with cloners and effectors, bend and warp it with deformers, and style it with "
      "layered fills, strokes and live effects. Every suitable property can be keyed on the timeline, "
      "and Vecto re-evaluates only what changed, so complex scenes stay interactive.</p>"
      "<p style=\"line-height:145%\">It is written from the ground up in C++ with a GPU renderer, for "
      "designers and motion artists who want illustration-grade precision and procedural freedom in "
      "one tool.</p>"), "aboutBody", parent);
  text->setTextFormat(Qt::RichText);
  text->setWordWrap(true);
  text->setAlignment(Qt::AlignTop | Qt::AlignLeft);
  return text;
}

// Icon button opening a profile page; retints with the interface theme.
class ProfileLink final : public QPushButton {
 public:
  ProfileLink(QStringView icon, const QString& service, const QString& url, QWidget* parent)
      : QPushButton(parent), icon_(icon.toString()) {
    setObjectName(QStringLiteral("aboutProfileLink"));
    setProperty("iconButton", true);
    setFixedSize(28, 28);
    setIconSize({16, 16});
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("%1 · %2").arg(service, QString(url).remove(QStringLiteral("https://www."))
                                                                  .remove(QStringLiteral("https://"))));
    setAccessibleName(QStringLiteral("Open %1 profile").arg(service));
    connect(this, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    refresh();
  }

 protected:
  void changeEvent(QEvent* event) override {
    QPushButton::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) refresh();
  }

 private:
  void refresh() {
    setIcon(ui_icon(icon_, iconSize(), theme_color(QColor("#A6A8A1")).name().toLatin1(), devicePixelRatioF()));
  }

  QString icon_;
};

// Name with an optional profile link beside it.
QWidget* person(const QString& name, QStringView icon, const QString& service, const QString& url,
                QWidget* parent) {
  auto* row_widget = new QWidget(parent);
  auto* row = new QHBoxLayout(row_widget);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(6);
  row->addWidget(label(name, "aboutPerson", row_widget));
  row->addWidget(new ProfileLink(icon, service, url, row_widget));
  row->addStretch(1);
  return row_widget;
}

QWidget* credits_page(QWidget* parent) {
  auto* page = new QWidget(parent);
  auto* column = new QVBoxLayout(page);
  column->setContentsMargins(0, 6, 0, 0);
  column->setSpacing(4);
  column->addWidget(label(QStringLiteral("CREATED BY"), "aboutSection", page));
  column->addWidget(person(QStringLiteral("Aydin Yanik"), u"github", QStringLiteral("GitHub"),
                           QStringLiteral("https://github.com/aydinyanik"), page));
  column->addSpacing(22);
  column->addWidget(label(QStringLiteral("SPECIAL THANKS"), "aboutSection", page));
  column->addWidget(person(QStringLiteral("Alex Katunar"), u"linkedin", QStringLiteral("LinkedIn"),
                           QStringLiteral("https://www.linkedin.com/in/alekskatunar/"), page));
  column->addWidget(label(QStringLiteral("For his help in making Vecto."), "aboutMuted", page));
  column->addSpacing(22);
  column->addWidget(label(QStringLiteral("OPEN SOURCE"), "aboutSection", page));
  auto* open_source = label(QStringLiteral(
      "Vecto stands on the shoulders of many open-source projects. Their licenses are listed under "
      "Open-source licenses."), "aboutBody", page);
  open_source->setWordWrap(true);
  column->addWidget(open_source);
  column->addStretch(1);
  return page;
}

}  // namespace

void show_about_dialog(QWidget* parent) {
  QDialog dialog(parent);
  dialog.setObjectName(QStringLiteral("aboutDialog"));
  dialog.setWindowTitle(QStringLiteral("About Vecto"));
  dialog.setModal(true);
  dialog.setPalette(product_palette());
  dialog.setStyleSheet(product_theme() + standard_scrollbar_theme() + about_theme());
  auto* root = new QVBoxLayout(&dialog);
  root->setSizeConstraint(QLayout::SetFixedSize);
  root->setContentsMargins(1, 1, 1, 1);
  root->setSpacing(0);

  auto* header = new WindowHeader(&dialog, true);
  header->setFixedHeight(44);
  auto* title_row = new QHBoxLayout(header);
  title_row->setContentsMargins(20, 0, 52, 0);
  title_row->addWidget(label(dialog.windowTitle(), "aboutHeading", header));
  root->addWidget(header);
  root->addWidget(divider(&dialog));

  auto* body = new QVBoxLayout;
  body->setContentsMargins(30, 24, 30, 0);
  body->setSpacing(0);
  root->addLayout(body);
  body->addWidget(create_about_snake(&dialog), 0, Qt::AlignHCenter);
  body->addSpacing(20);
  auto* identity = new QHBoxLayout;
  identity->setSpacing(12);
  identity->addWidget(label(QStringLiteral("Vecto"), "aboutTitle", &dialog), 0, Qt::AlignBaseline);
  identity->addWidget(label(QStringLiteral("Non-destructive vector design and motion"), "aboutTagline", &dialog),
                      0, Qt::AlignBaseline);
  identity->addStretch(1);
  identity->addWidget(label(QStringLiteral("Version " VECTO_VERSION), "aboutVersion", &dialog), 0,
                      Qt::AlignVCenter);
  body->addLayout(identity);
  body->addSpacing(14);

  auto* tabs = new QTabBar(&dialog);
  tabs->setObjectName(QStringLiteral("aboutTabs"));
  tabs->setDrawBase(false);
  tabs->setExpanding(false);
  tabs->addTab(QStringLiteral("Overview"));
  tabs->addTab(QStringLiteral("Credits"));
  tabs->addTab(QStringLiteral("Open-source licenses"));
  body->addWidget(tabs);
  body->addWidget(divider(&dialog));
  body->addSpacing(16);
  auto* pages = new QStackedWidget(&dialog);
  pages->setFixedSize(kContentWidth, 290);
  pages->addWidget(overview_page(pages));
  pages->addWidget(credits_page(pages));
  pages->addWidget(create_about_licenses(pages));
  QObject::connect(tabs, &QTabBar::currentChanged, pages, &QStackedWidget::setCurrentIndex);
  body->addWidget(pages);
  body->addSpacing(20);

  root->addWidget(divider(&dialog));
  auto* footer = new QHBoxLayout;
  footer->setContentsMargins(30, 14, 22, 14);
  footer->addWidget(label(QStringLiteral("Made by Aydin Yanik"), "aboutMuted", &dialog));
  footer->addStretch(1);
  auto* close = new QPushButton(QStringLiteral("Close"), &dialog);
  close->setObjectName(QStringLiteral("aboutClose"));
  close->setDefault(true);
  QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
  footer->addWidget(close);
  root->addLayout(footer);
  dialog.exec();
}

}  // namespace vecto::ui::windows
