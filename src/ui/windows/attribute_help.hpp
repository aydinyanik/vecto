#pragma once

#include <QtCore/QStringList>
#include <QtCore/QUrl>
#include <functional>

class QMenu;
class QWidget;

namespace vecto::ui::windows {
// Widget property naming a catalogued help ID shown before the field's own description,
// such as why another control currently overrides this field.
inline constexpr auto attribute_help_override_key = "attributeHelpOverride";
// Widget property filling the override note's %1, such as the name of the overriding object.
inline constexpr auto attribute_help_override_argument_key = "attributeHelpOverrideArgument";
// Widget property that, while true, shows no hover help for the field (it would cover
// what the pointer is working on, such as a picture being scrubbed).
inline constexpr auto attribute_help_paused_key = "attributeHelpPaused";
// Providers resolve component addresses when the menu opens, after selection changes.
void bind_attribute_help(QWidget* field, QString property = {},
                         std::function<QStringList()> properties = {}, QString label = {});
// Retire transient canvas help when its hover target is no longer active.
void clear_attribute_help(QWidget* field);
QWidget* attribute_help_field(QWidget* widget);
QUrl attribute_help_url(QWidget* field);
QString attribute_help_text(QWidget* field);
QString attribute_help_tooltip(QWidget* field);
void append_attribute_help(QMenu& menu, QWidget* field);
// Start page of the bundled offline manual.
QUrl help_home_url();
// Opens a bundled help page in the default browser, or explains why it cannot.
void open_help_page(QWidget* parent, const QUrl& url);
} // namespace vecto::ui::windows
