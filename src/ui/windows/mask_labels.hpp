#pragma once
#include "vecto/core/document.hpp"
#include <QtCore/QString>

namespace vecto::ui::windows {
QString mask_row_label(const core::Document& document, const core::Uuid& definition,
                              const core::EffectEntry& mask);
} // namespace vecto::ui::windows
