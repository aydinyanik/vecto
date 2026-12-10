#pragma once
// Content-Aware Fill's floating settings, opened from the Pixel Select context bar.
#include "vecto/core/content_aware_fill.hpp"

#include <functional>

class QWidget;

namespace vecto_desktop {

// Shows the settings under `anchor`, starting from `initial`; Fill calls `fill`
// with the chosen settings. Clicking elsewhere or Cancel closes it unchanged.
void show_content_fill_popup(QWidget& anchor, const vecto::core::ContentFillOptions& initial,
                             std::function<void(const vecto::core::ContentFillOptions&)> fill);

}  // namespace vecto_desktop
