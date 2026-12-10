#include "print_presets.hpp"
#include "print_settings.hpp"
#include "vecto/application/output.hpp"
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QSettings>
#include <fstream>
#include <stdexcept>

namespace vecto_desktop {
namespace {
QString name(const QJsonValue& value) {
  if (!value.isString() || value.toString().trimmed().isEmpty() || value.toString().trimmed().size() > 80)
    throw std::runtime_error("Preset names must contain 1 to 80 characters");
  return value.toString().trimmed();
}
int index(const QJsonArray& entries, const QString& wanted) {
  for (qsizetype i = 0; i < entries.size(); ++i)
    if (entries[i].toObject().value("name").toString().compare(wanted, Qt::CaseInsensitive) == 0)
      return static_cast<int>(i);
  return -1;
}
void persist(const QJsonArray& entries) {
  QJsonArray custom;
  for (const auto& entry : entries)
    if (!entry.toObject().value("builtin").toBool()) custom.append(entry);
  if (custom.size() > 64) throw std::runtime_error("At most 64 saved print presets are supported");
  QSettings settings;
  settings.setValue("print/namedPresets", QJsonDocument(custom).toJson(QJsonDocument::Compact));
  settings.sync();
  if (settings.status() != QSettings::NoError) throw std::runtime_error("Cannot save print presets");
}
std::filesystem::path file_path(const QJsonObject& p) {
  if (!p.value("path").isString()) throw std::runtime_error("Choose an absolute JSON preset path");
  std::filesystem::path path(p.value("path").toString().toStdString());
  if (!path.is_absolute() || path.extension() != ".json")
    throw std::runtime_error("Choose an absolute .json preset path");
  return path;
}
}

QJsonArray print_presets() {
  vecto::application::PrintSettings everyday;
  auto proof = everyday;
  proof.scaling = vecto::application::PrintScale::actual;
  QJsonArray entries{
      QJsonObject{{"name", "Everyday"}, {"builtin", true}, {"settings", portable_print_settings(everyday)}},
      QJsonObject{{"name", "Actual-size proof"}, {"builtin", true}, {"settings", portable_print_settings(proof)}}};
  const auto bytes = QSettings{}.value("print/namedPresets").toByteArray();
  if (bytes.isEmpty()) return entries;
  if (bytes.size() > 256 * 1024) throw std::runtime_error("Saved print presets exceed the supported size");
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(bytes, &error);
  if (error.error != QJsonParseError::NoError || !document.isArray() || document.array().size() > 64)
    throw std::runtime_error("Saved print presets are invalid; existing settings were left untouched");
  for (const auto& value : document.array()) {
    const auto entry = value.toObject();
    const auto label = name(entry.value("name"));
    if (index(entries, label) >= 0 || !entry.value("settings").isObject())
      throw std::runtime_error("Saved print presets have duplicate names or invalid settings");
    entries.append(QJsonObject{{"name", label}, {"builtin", false},
        {"settings", validate_print_preset(entry.value("settings").toObject())}});
  }
  return entries;
}

QJsonObject find_print_preset(const QString& wanted) {
  const auto entries = print_presets();
  const auto found = index(entries, wanted);
  if (found < 0) throw std::runtime_error("Unknown print preset");
  return entries[found].toObject();
}

QString edit_print_preset(const QString& operation, const QJsonObject& p) {
  auto entries = print_presets();
  if (operation == "save" || operation == "import") {
    auto input = p;
    if (operation == "import") {
      QFile file(QString::fromStdString(file_path(p).string()));
      if (!file.open(QIODevice::ReadOnly) || file.size() > 65536)
        throw std::runtime_error("Cannot read preset; imports must be at most 64 KiB");
      QJsonParseError error;
      const auto document = QJsonDocument::fromJson(file.readAll(), &error);
      input = document.object();
      if (error.error != QJsonParseError::NoError || input.value("schema") != "vecto.print-preset" ||
          input.value("version") != 1)
        throw std::runtime_error("This file is not a supported Vecto print preset");
      if (p.contains("name")) input.insert("name", p.value("name"));
    }
    const auto label = name(input.value("name"));
    if (index(entries, label) >= 0) throw std::runtime_error("A print preset already has this name");
    if (!input.value("settings").isObject()) throw std::runtime_error("Preset settings must be an object");
    entries.append(QJsonObject{{"name", label}, {"builtin", false},
        {"settings", validate_print_preset(input.value("settings").toObject())}});
    persist(entries);
    return label;
  }
  const auto label = name(p.value("name"));
  const auto found = index(entries, label);
  if (found < 0) throw std::runtime_error("Unknown print preset");
  auto entry = entries[found].toObject();
  if (operation == "export") {
    const auto path = file_path(p);
    if (std::filesystem::exists(path)) throw std::runtime_error("Preset output exists; choose a new filename");
    const QJsonObject portable{{"schema", "vecto.print-preset"}, {"version", 1},
        {"name", label}, {"settings", entry.value("settings")}};
    const auto bytes = QJsonDocument(portable).toJson(QJsonDocument::Indented);
    vecto::application::OutputPublication publication(path, static_cast<std::uint64_t>(bytes.size()));
    std::ofstream stream(publication.file(), std::ios::binary);
    stream.write(bytes.constData(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    if (!stream) throw std::runtime_error("Cannot write print preset");
    publication.commit({});
    return label;
  }
  if (operation == "duplicate" || operation == "rename") {
    const auto replacement = name(p.value("new_name"));
    const auto collision = index(entries, replacement);
    if (collision >= 0 && (operation == "duplicate" || collision != found))
      throw std::runtime_error("A print preset already has this name");
    if (operation == "rename" && entry.value("builtin").toBool())
      throw std::runtime_error("Duplicate a built-in preset to give it another name");
    entry.insert("name", replacement);
    entry.insert("builtin", false);
    if (operation == "duplicate") entries.append(entry);
    else entries[found] = entry;
    persist(entries);
    return replacement;
  }
  if (operation != "delete") throw std::runtime_error("Unknown print preset operation");
  if (entry.value("builtin").toBool()) throw std::runtime_error("Built-in print presets cannot be deleted");
  entries.removeAt(found);
  persist(entries);
  return {};
}
}  // namespace vecto_desktop
