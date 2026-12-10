#pragma once

#include "vecto/core/document.hpp"

#include <QtWidgets/QVBoxLayout>

#include <functional>
#include <string_view>

namespace vecto::ui::windows {

// Groups and pairs a shape primitive's existing Object rows in place. Rows keep
// their parent widget and bindings; only their order in `layout` changes. Group
// headings appear only when the panel holds every row of a multi-group kind, so a
// heterogeneous selection's common subset is paired without a misleading title.
// Pattern Grid, QR Code and Line Grid arrange their own rows.
void arrange_primitive_rows(QVBoxLayout* layout, QWidget* owner, core::PrimitiveKind kind,
                            const std::function<QWidget*(std::string_view)>& row_of);

}  // namespace vecto::ui::windows
