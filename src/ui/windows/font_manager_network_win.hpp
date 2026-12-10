#pragma once

#include "font_manager_service.hpp"
#include "https_download.hpp"

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <atomic>
#include <cstdint>
#include <optional>

namespace vecto::ui::windows::font_manager_internal {

[[nodiscard]] bool allowed_font_manager_url(const QString& url, bool font_payload);
[[nodiscard]] HttpResult bounded_https_get(
    const QString& url, std::uint64_t maximum_bytes, bool font_payload,
    const std::atomic_bool& canceled, FontTransferProgress progress = {});
[[nodiscard]] QString opaque_id(QStringView prefix, const QByteArray& material);
[[nodiscard]] bool supported_font_bytes(const QByteArray& bytes, bool allow_woff2,
                                        QString* format = nullptr);

}  // namespace vecto::ui::windows::font_manager_internal
