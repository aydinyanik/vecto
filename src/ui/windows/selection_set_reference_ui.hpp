#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/object_output.hpp"
#include <QtCore/QMimeData>
#include <QtCore/QModelIndex>

namespace vecto::ui::windows {

inline constexpr auto kSelectionSetReferenceMime = "application/x-vecto-selection-set-reference";

std::optional<core::SelectionSetRef> selection_set_from_index(const QModelIndex& row);

QByteArray selection_set_mime_data(const core::SelectionSetRef& ref);

std::optional<core::SelectionSetRef> selection_set_from_mime(const QMimeData* mime);

// Resolve only the assigned/requested reference, never enumerate the scene.
QString selection_set_name(const core::Document& document, const core::SelectionSetRef& ref,
                                  bool require_published = false);

}  // namespace vecto::ui::windows
