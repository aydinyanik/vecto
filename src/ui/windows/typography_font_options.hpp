#pragma once
#include "vecto/core/editor_types.hpp"
#include <QtCore/QtEndian>
#include <QtGui/QFontDatabase>
#include <QtGui/QRawFont>
#include <algorithm>
#include <optional>
#include <set>

namespace vecto::ui::windows {
struct TypographyFontOptions {
  struct Weight { double value; QString name; bool operator==(const Weight&) const = default; };
  std::vector<Weight> weights;
  std::set<std::string> features;
  double minimum{1}, maximum{1000};
  bool variable{};
};

QString typography_weight_description(const TypographyFontOptions& options);

QRawFont typography_requested_font(const QString& family, const QString& style);

std::optional<quint16> typography_variable_weight_axis(const QByteArray& axes);

TypographyFontOptions typography_font_options(const core::EditorServices& editor,
    const QString& family, const QString& style);
} // namespace vecto::ui::windows
