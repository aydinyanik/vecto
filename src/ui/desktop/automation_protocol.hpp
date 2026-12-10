#pragma once
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/material.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <stdexcept>

namespace vecto::core { class Document; struct EditorServices; }
namespace vecto_desktop::automation {
struct Error final : std::runtime_error {
  QString code;
  Error(QString category, const char* message) : std::runtime_error(message), code(std::move(category)) {}
};
[[nodiscard]] QString text(std::string_view);
[[nodiscard]] QString string(const QJsonObject&, const QString& key, int maximum = 128);
[[nodiscard]] double number(const QJsonObject&, const QString& key);
[[nodiscard]] QJsonObject object(const QJsonObject&, const QString& key);
// A gradient stop object's optional section shape: "interpolation" (linear, smooth,
// ease_in, ease_out or sharp) and "midpoint" (0.05-0.95); absent members keep the defaults.
void read_gradient_stop_shape(const QJsonObject& stop, vecto::core::GradientStop& target);
void write_gradient_stop_shape(QJsonObject& stop, const vecto::core::GradientStop& source);
[[nodiscard]] QJsonObject state(const vecto::core::AutomationState&);
[[nodiscard]] vecto::core::AutomationState state(const QJsonObject&, const vecto::core::AutomationState& current);
[[nodiscard]] QJsonObject value(const vecto::core::AnimationValue&);
[[nodiscard]] std::vector<vecto::core::RectangleStep> steps(const QJsonObject&);
[[nodiscard]] QJsonObject receipt(const vecto::core::RectangleReceipt&);
[[nodiscard]] QJsonArray properties();
[[nodiscard]] QJsonArray inspect(const vecto::core::Document&, const QJsonObject&);
[[nodiscard]] QJsonObject document(vecto::core::EditorServices&);
[[nodiscard]] QJsonObject inspect(vecto::core::EditorServices&, const QJsonObject&);
} // namespace vecto_desktop::automation
