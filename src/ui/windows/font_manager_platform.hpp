#pragma once
#include <QtCore/QString>
namespace vecto::ui::windows::font_manager_internal {
[[nodiscard]] QString stored_google_key(QString* error = nullptr);
[[nodiscard]] QString user_fonts_directory();
[[nodiscard]] bool register_user_font(const QString& destination, const QString& family,
    const QString& style, const QString& format, QString* registration, QString* error);
[[nodiscard]] bool remove_user_font(const QString& path, const QString& registration, QString* error);
[[nodiscard]] bool reveal_font_file(const QString& path, QString* error);
void notify_fonts_changed();
}  // namespace vecto::ui::windows::font_manager_internal
