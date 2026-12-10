#pragma once

#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMimeData>

#include <algorithm>
#include <optional>

namespace vecto::ui::windows {

inline constexpr const char* kAppearanceEntryMime =
    "application/x-vecto-appearance-entry";

struct AppearanceDragPayload final {
  core::AppearanceTarget source;
  core::Uuid entry;
};

QByteArray encode_appearance_drag(const AppearanceDragPayload& payload);

std::optional<AppearanceDragPayload> decode_appearance_drag(
    const QMimeData* mime);

const core::AppearanceEntry* resolve_appearance_drag(
    const QMimeData* mime, const core::Document& document);

QMimeData* make_appearance_drag_mime(
    const AppearanceDragPayload& payload);

}  // namespace vecto::ui::windows
