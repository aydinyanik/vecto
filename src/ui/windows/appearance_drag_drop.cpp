#include "appearance_drag_drop.hpp"

namespace vecto::ui::windows {

QByteArray encode_appearance_drag(const AppearanceDragPayload& payload) {
  QJsonObject object;
  object.insert(QStringLiteral("ownerKind"),
      payload.source.kind == core::AppearanceOwnerKind::base
          ? QStringLiteral("base") : QStringLiteral("style"));
  object.insert(QStringLiteral("owner"),
                QString::fromStdString(payload.source.id.text()));
  object.insert(QStringLiteral("entry"),
                QString::fromStdString(payload.entry.text()));
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<AppearanceDragPayload> decode_appearance_drag(
    const QMimeData* mime) {
  if (!mime || !mime->hasFormat(kAppearanceEntryMime)) return std::nullopt;
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(
      mime->data(kAppearanceEntryMime), &error);
  if (error.error != QJsonParseError::NoError || !document.isObject())
    return std::nullopt;
  const auto object = document.object();
  const QString kind = object.value(QStringLiteral("ownerKind")).toString();
  const QString owner = object.value(QStringLiteral("owner")).toString();
  const QString entry = object.value(QStringLiteral("entry")).toString();
  if ((kind != QStringLiteral("base") && kind != QStringLiteral("style")) ||
      owner.isEmpty() || entry.isEmpty()) return std::nullopt;
  return AppearanceDragPayload{
      {kind == QStringLiteral("base") ? core::AppearanceOwnerKind::base
                                      : core::AppearanceOwnerKind::style_definition,
       core::Uuid{owner.toStdString()}},
      core::Uuid{entry.toStdString()}};
}

const core::AppearanceEntry* resolve_appearance_drag(
    const QMimeData* mime, const core::Document& document) {
  const auto payload = decode_appearance_drag(mime);
  if (!payload) return nullptr;
  const auto* entries = document.appearance.appearance_entries(payload->source);
  const auto found = entries
      ? std::ranges::find(*entries, payload->entry, &core::AppearanceEntry::id)
      : std::vector<core::AppearanceEntry>::const_iterator{};
  return entries && found != entries->end() ? &*found : nullptr;
}

QMimeData* make_appearance_drag_mime(
    const AppearanceDragPayload& payload) {
  auto* mime = new QMimeData;
  mime->setData(kAppearanceEntryMime, encode_appearance_drag(payload));
  return mime;
}

}  // namespace vecto::ui::windows
