#include "rig_synonym_settings.hpp"

#include <QtCore/QSettings>

namespace vecto::ui::windows {
namespace {
const QString kSynonymsKey = QStringLiteral("rigging/synonyms");
}  // namespace

core::RigSynonyms installed_rig_synonyms() {
  const auto stored = QSettings().value(kSynonymsKey).toString().toStdString();
  if (stored.empty()) return core::starter_rig_synonyms();
  std::string error;
  auto decoded = core::decode_rig_synonyms(stored, error);
  return decoded ? std::move(*decoded) : core::starter_rig_synonyms();
}

bool install_rig_synonyms(const core::RigSynonyms& synonyms) {
  QSettings settings;
  // The starter list stays unset, so a later starter list reaches users who never edited theirs.
  if (synonyms == core::starter_rig_synonyms()) settings.remove(kSynonymsKey);
  else settings.setValue(kSynonymsKey, QString::fromStdString(core::encode_rig_synonyms(synonyms)));
  settings.sync();
  return settings.status() == QSettings::NoError;
}

}  // namespace vecto::ui::windows
