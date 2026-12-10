#pragma once
#include <QtCore/QJsonObject>
#include <QtCore/QString>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-003 bounds, advertised in `hello`.
inline constexpr int kQueryPageItems = 500;
inline constexpr int kChangeRecords = 1000;
// Side-effect free, authored hierarchy pages with an opaque cursor bound to the state token.
[[nodiscard]] QJsonObject query(vecto::core::EditorServices&, const QJsonObject& params);
// Nodes changed since a state-token watermark, from the document's bounded change log.
[[nodiscard]] QJsonObject changes(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool selection_method(const QString& method);
// Runs one selection gesture on the editor thread; refusals carry per-target codes.
[[nodiscard]] QJsonObject selection_edit(const QString& method, const QJsonObject& params,
                                         vecto::core::EditorServices&);
}  // namespace vecto_desktop::automation
