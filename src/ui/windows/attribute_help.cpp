#include "attribute_help.hpp"
#include "product_dialog.hpp"
#include "attribute_tooltips.hpp"
#include "animation_field_surface.hpp"
#include "ui/field_menu_command.hpp"
#include "ui/numeric_field.hpp"
#include "input_glyphs.hpp"
#include "ui_theme_colors.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QtMath>
#include <QtGui/QDesktopServices>
#include <QtGui/QFontMetrics>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QTextDocument>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QAbstractSlider>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QToolTip>

namespace vecto::ui::windows {
namespace {
QString animation_badge(QString text, const QWidget& field) {
  if (!text.isEmpty()) text[0] = text[0].toUpper();
  QFont font = QToolTip::font();
  const QFontMetrics metrics(font, &field);
  const QSize size(metrics.horizontalAdvance(text) + 12, metrics.height() + 6);
  // Match the destination screen instead of downsampling a fixed 2x bitmap at
  // fractional desktop scales. Keep point-size fonts on the widget's logical DPI.
  const qreal scale = field.devicePixelRatioF();
  QImage image(QSize(qCeil(size.width() * scale), qCeil(size.height() * scale)),
               QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(scale);
  image.setDotsPerMeterX(qRound(field.logicalDpiX() / .0254));
  image.setDotsPerMeterY(qRound(field.logicalDpiY() / .0254));
  image.fill(Qt::transparent);
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(theme_color(QColor("#777777")), 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(QRectF(QPointF(.5, .5), QSizeF(size) - QSizeF(1, 1)),
                          ui_corner_radius(4, &field), ui_corner_radius(4, &field));
  painter.setFont(font);
  painter.setPen(theme_color(QColor("#CCCCCC")));
  painter.drawText(QRect(QPoint{}, size), Qt::AlignCenter, text);
  painter.end();
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  return QStringLiteral("<p style=\"margin:0 0 6px 0;\"><img width=\"%1\" height=\"%2\" alt=\"%3\" src=\"data:image/png;base64,%4\"></p>")
      .arg(size.width()).arg(size.height()).arg(text.toHtmlEscaped(), QString::fromLatin1(bytes.toBase64()));
}

constexpr auto binding_key = "attributeHelpBinding";
class HelpBinding final : public QObject {
 public:
  explicit HelpBinding(QWidget* field) : QObject(field) {}
  QString property, label;
  std::function<QStringList()> properties;
};
HelpBinding* binding(QWidget* field) {
  return dynamic_cast<HelpBinding*>(field->property(binding_key).value<QObject*>());
}
QString plain(QString text) {
  QTextDocument document;
  document.setHtml(text);
  return document.toPlainText().trimmed();
}
QString normalized(QString property) {
  // Component identities are document-local; help addresses describe their schema.
  static const QRegularExpression uuid(QStringLiteral(
      "^(?:[0-9a-fA-F]{32}|[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
  auto parts = property.split('.');
  for (auto& part : parts) if (uuid.match(part).hasMatch()) part = QStringLiteral("item");
  return parts.join('.');
}
QString label_for(QWidget* field) {
  if (auto* help = binding(field); help && !help->label.isEmpty()) return plain(help->label);
  if (auto* numeric = dynamic_cast<ui::ScrubbableDoubleSpinBox*>(field);
      numeric && !numeric->fieldLabel().isEmpty()) return numeric->fieldLabel();
  if (!field->accessibleName().isEmpty()) return plain(field->accessibleName());
  if (auto* button = qobject_cast<QAbstractButton*>(field); button && !button->text().isEmpty())
    return plain(button->text()).remove('&');
  if (auto* parent = field->parentWidget())
    if (auto* form = qobject_cast<QFormLayout*>(parent->layout()))
      if (auto* label = qobject_cast<QLabel*>(form->labelForField(field))) return plain(label->text());
  return field->objectName().isEmpty() ? QStringLiteral("Inspector attribute") : field->objectName();
}
QStringList properties_for(QWidget* field) {
  QStringList properties;
  if (auto* help = binding(field)) {
    if (!help->property.isEmpty()) properties.push_back(help->property);
    if (help->properties) properties.append(help->properties());
  }
  if (!field->objectName().isEmpty()) properties.push_back(field->objectName());
  for (auto& property : properties) property = normalized(property);
  properties.removeDuplicates();
  return properties;
}
QString help_directory() {
  const QDir app(QCoreApplication::applicationDirPath());
  for (const auto* relative : {"help", "../share/vecto/help", "../Resources/help"}) {
    const auto path = app.filePath(QString::fromLatin1(relative));
    if (QFile::exists(QDir(path).filePath(QStringLiteral("index.html")))) return path;
  }
  return app.filePath(QStringLiteral("help"));
}
QJsonObject help_index(const QString& directory) {
  static QString loaded;
  static QJsonObject index;
  if (loaded != directory) {
    QFile file(QDir(directory).filePath(QStringLiteral("attribute-index.json")));
    if (file.open(QIODevice::ReadOnly)) {
      index = QJsonDocument::fromJson(file.readAll()).object();
      loaded = directory;
    }
  }
  return index;
}
bool control(QWidget* widget) {
  return qobject_cast<QAbstractButton*>(widget) || qobject_cast<QAbstractSpinBox*>(widget) ||
      qobject_cast<QComboBox*>(widget) || qobject_cast<QLineEdit*>(widget) ||
      qobject_cast<QTextEdit*>(widget) || qobject_cast<QPlainTextEdit*>(widget) ||
      qobject_cast<QAbstractSlider*>(widget) || qobject_cast<QAbstractItemView*>(widget);
}
} // namespace

void bind_attribute_help(QWidget* field, QString property,
                         std::function<QStringList()> properties, QString label) {
  if (!field) return;
  auto* help = binding(field);
  if (!help) {
    help = new HelpBinding(field);
    field->setProperty(binding_key, QVariant::fromValue<QObject*>(help));
  }
  if (!property.isEmpty()) help->property = std::move(property);
  if (properties) help->properties = std::move(properties);
  if (!label.isEmpty()) help->label = std::move(label);
  // Component providers can depend on controls still being constructed. Resolve
  // those lazily on hover or Help; static fields can expose their tip immediately.
  const auto description = attribute_tooltip(normalized(help->property.isEmpty() ? field->objectName() : help->property));
  if (!description.isEmpty()) field->setToolTip(description);
  AnimationFieldInteraction::enableHelp();
}

void clear_attribute_help(QWidget* field) {
  if(!field)return;
  delete binding(field);
  field->setProperty(binding_key,{});
  field->setToolTip({});
  QToolTip::hideText();
}

QWidget* attribute_help_field(QWidget* widget) {
  if (auto* label = qobject_cast<QLabel*>(widget)) {
    if (label->buddy()) widget = label->buddy();
    else if (auto* parent = label->parentWidget())
      if (auto* form = qobject_cast<QFormLayout*>(parent->layout()))
        for (int row = 0; row < form->rowCount(); ++row)
          if (auto* item = form->itemAt(row, QFormLayout::LabelRole); item && item->widget() == label)
            if (auto* field = form->itemAt(row, QFormLayout::FieldRole); field && field->widget())
              widget = field->widget();
  }
  QWidget* candidate{};
  for (auto* current = widget; current; current = current->parentWidget()) {
    // Stack lists (Appearance, Audio FX) own their row menus; they are not property fields.
    if (current->property("attributeHelpExcluded").toBool()) return nullptr;
    if (binding(current) || current->property("scrubbableNumeric").toBool() ||
        current->property("hasPropertyReset").toBool()) return current;
    if (!current->objectName().isEmpty() &&
        !attribute_tooltip(normalized(current->objectName())).isEmpty()) return current;
    if (control(current) && (!candidate || qobject_cast<QComboBox*>(current) ||
                             qobject_cast<QAbstractSpinBox*>(current))) candidate = current;
    if (current->property("attributeHelpScope").toBool()) return candidate;
  }
  return nullptr;
}

QString attribute_help_text(QWidget* field) {
  if (!field) return {};
  QString description;
  for (const auto& property : properties_for(field)) {
    // Custom controls carry document-authored descriptions. The catalog is a
    // type-level fallback, not a replacement for the author's per-control help.
    if (property.startsWith(QStringLiteral("custom.")) && !field->toolTip().isEmpty()) {
      description = plain(field->toolTip());
      break;
    }
    if (const auto text = attribute_tooltip(property); !text.isEmpty()) { description = text; break; }
  }
  if (description.isEmpty()) description = plain(field->toolTip());
  // A field another control currently overrides says so first (catalogued help ID).
  if (const auto note = field->property(attribute_help_override_key).toString(); !note.isEmpty()) {
    auto reason = attribute_tooltip(note);
    if (const auto argument = field->property(attribute_help_override_argument_key).toString(); !argument.isEmpty())
      reason = reason.arg(argument);
    description = description.isEmpty() ? reason : reason + QStringLiteral("\n\n") + description;
  }
  const auto numeric_help = attribute_tooltip(QStringLiteral("NumericFieldPresentation"));
  if (field->property("scrubbableNumeric").toBool() && !description.endsWith(numeric_help))
    description += QStringLiteral("\n\n") + numeric_help;
  return description;
}

QString attribute_help_tooltip(QWidget* field) {
  if (!field) return {};
  auto description = attribute_help_text(field);
  auto status = field->property("animationStatusTip").toString();
  if (description.isEmpty() && status.isEmpty()) return {};
  const bool numeric = field->property("scrubbableNumeric").toBool();
  const auto precision = attribute_tooltip(QStringLiteral("NumericFieldPresentation"));
  if (numeric && !precision.isEmpty() && description.endsWith(precision))
    description.chop(precision.size());
  description = description.trimmed();
  const auto key_help = QStringLiteral(" · Alt-click label/surface to set key; right-click for animation actions");
  const bool keying = status.contains(key_help);
  status.remove(key_help);
  const auto paragraph = [](QString text, const QString& style) {
    return QStringLiteral("<p style=\"margin:0 0 6px 0;%1\">%2</p>")
        .arg(style, text.toHtmlEscaped().replace('\n', QStringLiteral("<br>")));
  };
  // Canonical tones resolve through the shared theme adapter, including custom
  // palettes. Recompute on hover/live palette changes rather than retaining HTML.
  const auto primary = theme_color(QColor("#CCCCCC")).name();
  const auto heading = theme_color(QColor("#F0F0F0")).name();
  const auto secondary = theme_color(QColor("#999999")).name();
  const auto footer = theme_color(QColor("#202020")).name();
  const auto divider = theme_color(QColor("#444444")).name();
  // A restrained line length, distinct title, and secondary details. Keep the
  // source tooltip plain for accessibility and the Help context payload.
  QString html = QStringLiteral("<qt><!--vecto-attribute-help--><table width=\"360\" cellspacing=\"0\" cellpadding=\"0\">"
                                "<tr><td style=\"padding:10px 12px 4px 12px;\">");
  html += paragraph(label_for(field), QStringLiteral("font-size:large;font-weight:600;color:%1;").arg(heading));
  if (!description.isEmpty()) html += paragraph(description, QStringLiteral("color:%1;").arg(primary));
  const auto detail_style = QStringLiteral("font-size:small;color:%1;").arg(secondary);
  const auto animation_state = field->property("animationState").toString();
  if (!animation_state.isEmpty() && status.startsWith(animation_state)) {
    html += animation_badge(animation_state, *field);
    status = status.mid(animation_state.size()).trimmed();
  }
  if (!status.isEmpty()) html += paragraph(status, detail_style);
  // A disabled or locked field takes no drags, typing or keys, so it lists no actions.
  if ((numeric || keying) && field->isEnabled() && !field->property("linkLocked").toBool()) {
    // Separate the actions from the prose; columns keep all descriptions aligned.
    html += QStringLiteral("</td></tr><tr><td bgcolor=\"%1\" style=\"border-top:1px solid %2;padding:6px 12px;color:%3;\">"
                           "<table cellspacing=\"0\" cellpadding=\"0\">").arg(footer, divider, primary);
    QFont cap = QToolTip::font();
    cap.setPixelSize(11);
    const auto row = [&](const QStringList& keys, const QString& action) {
      QString symbols;
      for (const auto& key : keys) symbols += input_glyph_html(cap, key);
      return QStringLiteral("<tr><td valign=\"middle\" style=\"padding:3px 12px 3px 0;\">%1</td>"
                            "<td valign=\"middle\" style=\"padding:3px 0;\">%2</td></tr>")
          .arg(symbols, action.toHtmlEscaped());
    };
    if (numeric) {
      html += row({QStringLiteral("LMB")}, QStringLiteral("Drag to adjust · Click to type"));
    }
    if (keying) {
      html += row({QStringLiteral("Alt"), QStringLiteral("LMB")}, QStringLiteral("Click label or surface to set key"));
      html += row({QStringLiteral("RMB")}, QStringLiteral("Animation and field actions"));
    }
    html += QStringLiteral("</table>");
  }
  return html + QStringLiteral("</td></tr></table></qt>");
}

QUrl attribute_help_url(QWidget* field) {
  const auto directory = help_directory();
  const auto properties = properties_for(field);
  const auto index = help_index(directory);
  for (const auto& property : properties) {
    const auto target = index.value(property).toString();
    if (!target.isEmpty()) {
      auto url = QUrl::fromLocalFile(QDir(directory).filePath(target.section('#', 0, 0)));
      url.setFragment(target.section('#', 1));
      return url;
    }
  }
  // Uncatalogued/custom fields still have exact contextual help, without shipping
  // selected document values or assuming that a widget name is a core property ID.
  const auto label = label_for(field);
  const auto id = properties.isEmpty() ? label : properties.front();
  QJsonObject context{{"label", label}, {"id", id}, {"description", attribute_help_text(field)}};
  if (auto* combo = qobject_cast<QComboBox*>(field)) {
    QJsonArray choices;
    for (int i = 0; i < combo->count(); ++i) choices.append(combo->itemText(i));
    context.insert("choices", choices);
    context.insert("type", "Choice");
  } else if (qobject_cast<QAbstractSpinBox*>(field)) context.insert("type", "Number");
  else if (auto* button = qobject_cast<QAbstractButton*>(field); button && button->isCheckable())
    context.insert("type", "Boolean");
  else if (qobject_cast<QLineEdit*>(field) || qobject_cast<QTextEdit*>(field) || qobject_cast<QPlainTextEdit*>(field))
    context.insert("type", "Text");
  auto url = QUrl::fromLocalFile(QDir(directory).filePath(QStringLiteral("inspector-field.html")));
  // Encode '+' as well: browser URLSearchParams treats a literal '+' as a space.
  const auto json = QString::fromUtf8(QJsonDocument(context).toJson(QJsonDocument::Compact));
  url.setQuery(QStringLiteral("context=") + QString::fromLatin1(QUrl::toPercentEncoding(json)));
  url.setFragment(id);
  return url;
}

void append_attribute_help(QMenu& menu, QWidget* field) {
  if (!field || menu.findChild<QAction*>(QStringLiteral("attributeHelp"))) return;
  if (!menu.actions().isEmpty() && !menu.actions().back()->isSeparator()) menu.addSeparator();
  auto* action = menu.addAction(QStringLiteral("Help"));
  action->setObjectName(QStringLiteral("attributeHelp"));
  const auto url = attribute_help_url(field);
  action->setData(url);
  QObject::connect(action, &QAction::triggered, field, [field, url] {
    ui::run_field_menu_command(field, field, [field, url] { open_help_page(field, url); });
  });
}

QUrl help_home_url() { return QUrl::fromLocalFile(QDir(help_directory()).filePath(QStringLiteral("index.html"))); }

void open_help_page(QWidget* parent, const QUrl& url) {
  if (!QFile::exists(url.toLocalFile()) || !QDesktopServices::openUrl(url))
    show_message(parent, DialogTone::warning, QStringLiteral("Vecto Help"),
                 QStringLiteral("The local help page could not be opened. Rebuild or reinstall Vecto with its bundled help."));
}
} // namespace vecto::ui::windows
