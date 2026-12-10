#include "automation_tool_settings.hpp"
#include "automation_protocol.hpp"
#include "desktop_shell.hpp"
#include "../windows/product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/tool_commands.hpp"

namespace vecto_desktop::automation {
QJsonObject tool_settings(DesktopShell& shell, const QJsonObject& params) {
  for (auto key = params.begin(); key != params.end(); ++key)
    if (key.key() != QStringLiteral("keep_children_in_place"))
      throw Error("invalid_request", "tool_settings accepts only keep_children_in_place");
  auto& tools = shell.editor().tools;
  if (params.contains(QStringLiteral("keep_children_in_place"))) {
    const auto value = params.value(QStringLiteral("keep_children_in_place"));
    if (!value.isBool()) throw Error("invalid_request", "keep_children_in_place is true or false");
    tools.set_keep_children_in_place(value.toBool());
    shell.canvas().sync_keep_children_control();
  }
  return {{"keep_children_in_place", tools.keep_children_in_place()}};
}
}  // namespace vecto_desktop::automation
