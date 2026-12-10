#include "attribute_tooltips.hpp"
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <algorithm>
#include <vector>

static void initialize_attribute_tooltips() { Q_INIT_RESOURCE(vecto_attribute_tooltips); }

namespace vecto::ui::windows {
namespace {
struct Rule { QString pattern, text; QRegularExpression expression; qsizetype specificity; };
struct Tooltips {
  QHash<QString, QString> exact;
  std::vector<Rule> patterns;
  Tooltips() {
    initialize_attribute_tooltips();
    const QDir directory(QStringLiteral(":/vecto/help/tooltips"));
    for (const auto& name : directory.entryList({"*.json"}, QDir::Files, QDir::Name)) {
      QFile file(directory.filePath(name));
      if (!file.open(QIODevice::ReadOnly)) continue;
      const auto entries = QJsonDocument::fromJson(file.readAll()).object();
      for (auto it = entries.begin(); it != entries.end(); ++it) {
        if (!it.key().contains('*')) exact.insert(it.key(), it.value().toString());
        else patterns.push_back({it.key(), it.value().toString(),
            QRegularExpression(QRegularExpression::wildcardToRegularExpression(it.key())),
            it.key().size() - it.key().count('*')});
      }
    }
    std::ranges::sort(patterns, [](const Rule& a, const Rule& b) {
      return a.specificity != b.specificity ? a.specificity > b.specificity : a.pattern < b.pattern;
    });
  }
  QString lookup(const QString& property, int depth = 0) const {
    if (depth > 4) return {};
    if (const auto it = exact.constFind(property); it != exact.cend())
      return it->startsWith('@') ? lookup(it->mid(1), depth + 1) : *it;
    for (const auto& rule : patterns) {
      if (!rule.expression.match(property).hasMatch()) continue;
      if (!rule.text.startsWith('@')) return rule.text;
      const auto star = rule.pattern.indexOf('*');
      const auto captured = property.mid(star, property.size() - rule.pattern.size() + 1);
      return lookup(QString(rule.text.mid(1)).replace('*', captured), depth + 1);
    }
    return {};
  }
};
} // namespace

QString attribute_tooltip(const QString& property) {
  static const Tooltips tooltips;
  // Controls are built many times (inspector, popover, idle prebuilds); a miss
  // tests every wildcard rule, so each property is resolved once.
  static QHash<QString, QString> resolved;
  if (const auto it = resolved.constFind(property); it != resolved.cend()) return *it;
  return *resolved.insert(property, tooltips.lookup(property));
}

QString attribute_action_tooltip(const QString& property) {
  // Rich text is what makes a Qt tooltip wrap; a long plain one is cut at the screen edge.
  return QStringLiteral("<qt>%1</qt>").arg(attribute_tooltip(property).toHtmlEscaped());
}
} // namespace vecto::ui::windows
