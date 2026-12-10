#include "selection_set_reference_ui.hpp"

#include "vecto/core/modifier_input.hpp"

namespace vecto::ui::windows {

std::optional<core::SelectionSetRef> selection_set_from_index(const QModelIndex& row) {
  if (!row.isValid()) return {};
  const auto kind = row.data(Qt::UserRole + 1).toString();
  const auto owner = row.data(Qt::UserRole + 2).toString().toStdString();
  std::string key;
  if (kind == QStringLiteral("point-selection-tag"))
    key = "points/" + row.data(Qt::UserRole).toString().toStdString();
  else if (kind == QStringLiteral("selection-set-output") || kind == QStringLiteral("member-selection-set"))
    key = row.data(Qt::UserRole + 3).toString().toStdString();
  core::SelectionSetRef result{core::Uuid{owner}, std::move(key)};
  return core::valid_selection_set_ref(result) ? std::optional{result} : std::nullopt;
}

QByteArray selection_set_mime_data(const core::SelectionSetRef& ref) {
  return QByteArray::fromStdString(ref.owner.text() + '\n' + ref.key);
}

std::optional<core::SelectionSetRef> selection_set_from_mime(const QMimeData* mime) {
  if (!mime || !mime->hasFormat(kSelectionSetReferenceMime)) return {};
  const auto parts = mime->data(kSelectionSetReferenceMime).split('\n');
  if (parts.size() != 2) return {};
  core::SelectionSetRef result{core::Uuid{parts[0].toStdString()}, parts[1].toStdString()};
  return core::valid_selection_set_ref(result) ? std::optional{result} : std::nullopt;
}

QString selection_set_name(const core::Document& document, const core::SelectionSetRef& ref,
                                  bool require_published) {
  if (require_published && ref.key.starts_with("generated/") &&
      !core::object_selection_enabled(document, ref.owner, ref.key)) return {};
  return QString::fromStdString(core::selection_set_display_name(document, ref));
}

}  // namespace vecto::ui::windows
