#pragma once
#include "asset_pack_service.hpp"

namespace vecto::ui::windows::icon_pack_detail {
QByteArray normalize_svg(const QByteArray&);
void append_icon(PreparedIconPack&, const QString& identity, const QString& name, const QString& variant, const QByteArray& svg);
void append_svg_file(PreparedIconPack&, const QString& path, const QByteArray&);
void append_javascript_file(PreparedIconPack&, const QString& path, const QByteArray&);
}  // namespace vecto::ui::windows::icon_pack_detail
