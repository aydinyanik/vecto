#include "lens_flare_preset_store.hpp"
#include "attribute_help.hpp"
#include "product_dialog.hpp"
#include "../../renderer/lens_flare_preview.hpp"

#include <QtCore/QByteArray>
#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QMetaObject>
#include <QtCore/QSaveFile>
#include <QtCore/QSettings>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QWidget>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
const QString kLibraryKey = QStringLiteral("effects/lensFlarePresets");
const QString kFavoritesKey = QStringLiteral("effects/lensFlarePresetFavorites");

QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

// "Name", "Name 2", ... : the first name no other preset uses.
std::string unique_name(const std::vector<const core::LensFlarePreset*>& presets, std::string name) {
  if (name.size() > core::kLensFlarePresetNameLength - 4) name.resize(core::kLensFlarePresetNameLength - 4);
  const auto taken = [&](const std::string& candidate) {
    return std::ranges::any_of(presets, [&](const core::LensFlarePreset* p) { return p->name == candidate; });
  };
  if (!taken(name)) return name;
  for (int n = 2;; ++n)
    if (const auto candidate = name + " " + std::to_string(n); !taken(candidate)) return candidate;
}
} // namespace

LensFlarePresetStore& LensFlarePresetStore::shared() {
  static LensFlarePresetStore store;
  return store;
}

LensFlarePresetStore::LensFlarePresetStore() {
  QSettings settings;
  const auto bytes = settings.value(kLibraryKey).toByteArray();
  if (!bytes.isEmpty()) {
    auto decoded = core::decode_lens_flare_presets(std::string_view(bytes.constData(), std::size_t(bytes.size())));
    // A damaged stored library loads empty rather than failing the gallery.
    if (decoded.error.empty()) user_ = std::move(decoded.presets);
  }
  favorites_ = settings.value(kFavoritesKey).toStringList();
}

std::vector<const core::LensFlarePreset*> LensFlarePresetStore::presets() const {
  std::vector<const core::LensFlarePreset*> all;
  for (const auto& preset : core::builtin_lens_flare_presets()) all.push_back(&preset);
  for (const auto& preset : user_) all.push_back(&preset);
  return all;
}

const core::LensFlarePreset* LensFlarePresetStore::find(std::string_view id) const {
  if (const auto* builtin = core::find_builtin_lens_flare_preset(id)) return builtin;
  const auto found = std::ranges::find(user_, id, &core::LensFlarePreset::id);
  return found == user_.end() ? nullptr : &*found;
}

core::LensFlarePreset* LensFlarePresetStore::find_user(std::string_view id) {
  const auto found = std::ranges::find(user_, id, &core::LensFlarePreset::id);
  return found == user_.end() ? nullptr : &*found;
}

const core::LensFlarePreset* LensFlarePresetStore::matching(const core::LensFlareSettings& settings) const {
  for (const auto* preset : presets())
    if (preset->values.elements.size() == settings.elements.size() &&
        core::lens_flare_shows_preset(settings, preset->values))
      return preset;
  return nullptr;
}

bool LensFlarePresetStore::favorite(std::string_view id) const { return favorites_.contains(text(id)); }

QString LensFlarePresetStore::set_favorite(std::string_view id, bool favorite) {
  if (!find(id)) return QStringLiteral("The preset no longer exists");
  if (favorite == this->favorite(id)) return {};
  if (favorite) favorites_.append(text(id));
  else favorites_.removeAll(text(id));
  return persist();
}

QString LensFlarePresetStore::save(core::LensFlarePreset preset, bool favorite, std::string* created) {
  if (user_.size() >= core::kLensFlareMaxUserPresets) return QStringLiteral("My Presets holds at most 256 presets");
  preset.id = core::make_uuid_v7().text();
  preset.builtin = false;
  if (!core::valid_lens_flare_preset(preset))
    return QStringLiteral("A preset needs a name and category (up to 64 characters) and at most 8 short tags");
  if (created) *created = preset.id;
  if (favorite) favorites_.append(text(preset.id));
  user_.push_back(std::move(preset));
  return persist();
}

QString LensFlarePresetStore::rename(std::string_view id, std::string name) {
  auto* preset = find_user(id);
  if (!preset) return find(id) ? QStringLiteral("Built-in presets are read-only; duplicate one to edit it")
                               : QStringLiteral("The preset no longer exists");
  if (name.empty() || name.size() > core::kLensFlarePresetNameLength)
    return QStringLiteral("A preset name has 1 to 64 characters");
  preset->name = std::move(name);
  return persist();
}

QString LensFlarePresetStore::remove(std::string_view id) {
  const auto found = std::ranges::find(user_, id, &core::LensFlarePreset::id);
  if (found == user_.end()) return find(id) ? QStringLiteral("Built-in presets cannot be deleted")
                                            : QStringLiteral("The preset no longer exists");
  favorites_.removeAll(text(id));
  user_.erase(found);
  return persist();
}

QString LensFlarePresetStore::duplicate(std::string_view id, std::string* created) {
  const auto* source = find(id);
  if (!source) return QStringLiteral("The preset no longer exists");
  auto copy = *source;
  copy.name = unique_name(presets(), source->name + " Copy");
  copy.values = core::renew_lens_flare_preset(copy.values);
  return save(std::move(copy), false, created);
}

QString LensFlarePresetStore::import_file(const QString& path, std::vector<std::string>* created) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || std::uint64_t(file.size()) > core::kLensFlarePresetFileLimit)
    return QStringLiteral("Unable to read the preset file (at most 8 MB)");
  const auto bytes = file.readAll();
  auto decoded = core::decode_lens_flare_presets(std::string_view(bytes.constData(), std::size_t(bytes.size())));
  if (!decoded.error.empty()) return QString::fromStdString(decoded.error);
  if (decoded.presets.empty()) return QStringLiteral("The preset file holds no presets");
  if (user_.size() + decoded.presets.size() > core::kLensFlareMaxUserPresets)
    return QStringLiteral("My Presets holds at most 256 presets");
  for (auto& preset : decoded.presets) {
    // Importing the same file twice adds copies; a preset's identity is never shared.
    if (find(preset.id)) preset.id = core::make_uuid_v7().text();
    if (created) created->push_back(preset.id);
    user_.push_back(std::move(preset));
  }
  return persist();
}

QString LensFlarePresetStore::export_file(const std::vector<std::string>& ids, const QString& path) const {
  std::vector<core::LensFlarePreset> chosen;
  for (const auto& id : ids) {
    const auto* preset = find(id);
    if (!preset) return QStringLiteral("The preset no longer exists");
    chosen.push_back(*preset);
  }
  if (chosen.empty()) return QStringLiteral("Choose presets to export");
  const auto bytes = core::encode_lens_flare_presets(chosen);
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes.data(), qint64(bytes.size())) != qint64(bytes.size()) ||
      !file.commit())
    return QStringLiteral("Unable to write the preset file");
  return {};
}

void LensFlarePresetStore::subscribe(QObject* receiver, std::function<void()> changed) {
  std::erase_if(listeners_, [](const auto& listener) { return !listener.first; });
  listeners_.emplace_back(receiver, std::move(changed));
}

QString LensFlarePresetStore::persist() {
  ++revision_;
  QSettings settings;
  const auto bytes = core::encode_lens_flare_presets(user_);
  settings.setValue(kLibraryKey, QByteArray(bytes.data(), qsizetype(bytes.size())));
  settings.setValue(kFavoritesKey, favorites_);
  settings.sync();
  notify();
  return settings.status() == QSettings::NoError ? QString{} : QStringLiteral("Unable to save the preset library");
}

void LensFlarePresetStore::notify() {
  const auto listeners = listeners_;
  for (const auto& [receiver, changed] : listeners)
    if (receiver) changed();
}

LensFlarePresetThumbnails& LensFlarePresetThumbnails::shared() {
  // Owned by the application object, so a pending render finishes while the shared GPU
  // preview device still exists (before static teardown).
  static QPointer<LensFlarePresetThumbnails> thumbnails;
  if (!thumbnails) thumbnails = new LensFlarePresetThumbnails(QCoreApplication::instance());
  return *thumbnails;
}

LensFlarePresetThumbnails::LensFlarePresetThumbnails(QObject* parent) : QObject(parent) {
  pool_.setMaxThreadCount(1);
}

LensFlarePresetThumbnails::~LensFlarePresetThumbnails() {
  pool_.clear();
  pool_.waitForDone();
}

QImage LensFlarePresetThumbnails::request(const core::LensFlarePreset& preset, QSize pixels, QObject* receiver,
                                          Ready ready) {
  // Content identity: equal values share one image whatever the preset is called.
  const auto encoded = core::encode_lens_flare_presets(
      std::vector{core::LensFlarePreset{{}, "-", "-", {}, false, preset.values}});
  const auto key = QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(encoded),
      QCryptographicHash::Sha1).toHex()) + QStringLiteral("@%1x%2").arg(pixels.width()).arg(pixels.height());
  if (const auto* image = images_.object(key)) return *image;
  if (pending_.contains(key)) {
    // Deliver to this requester too once the render lands.
    QPointer<QObject> target(receiver);
    QMetaObject::invokeMethod(this, [this, key, target, ready = std::move(ready)] {
      if (const auto* image = images_.object(key); image && target) ready(*image);
    }, Qt::QueuedConnection);
    return {};
  }
  pending_.insert(key);
  auto settings = core::default_lens_flare();
  settings = *core::apply_lens_flare_preset(settings, preset.values, core::LensFlarePresetMode::keep);
  QPointer<QObject> target(receiver);
  pool_.start([this, key, settings, pixels, target, ready = std::move(ready)] {
    const auto rgba = renderer::render_lens_flare_preview(settings, pixels.width(), pixels.height(),
                                                          core::Color{10, 12, 20, 255});
    QImage image;
    if (rgba.size() == std::size_t(pixels.width()) * std::size_t(pixels.height()) * 4)
      image = QImage(rgba.data(), pixels.width(), pixels.height(), pixels.width() * 4, QImage::Format_RGBA8888).copy();
    QMetaObject::invokeMethod(this, [this, key, image, target, ready] {
      pending_.remove(key);
      if (image.isNull()) return;
      images_.insert(key, new QImage(image), int(image.sizeInBytes()));
      if (target) ready(image);
    }, Qt::QueuedConnection);
  });
  return {};
}

std::string save_lens_flare_preset(QWidget* parent, const core::LensFlareSettings& settings,
                                   const std::function<void(QString)>& failed) {
  auto& store = LensFlarePresetStore::shared();
  ProductDialog dialog(parent, QStringLiteral("Save Lens Flare Preset"),
      QStringLiteral("Saves this look, its elements and groups to My Presets. The Light Source and occluders "
                     "stay with the shot."), DialogTone::question, u"bookmark-plus");
  dialog.setObjectName(QStringLiteral("LensFlareSavePresetDialog"));
  auto* body = new QWidget(&dialog);
  auto* form = new QFormLayout(body);
  form->setContentsMargins(0, 0, 0, 0);
  const auto* matched = store.matching(settings);
  auto* name = new QLineEdit(body);
  name->setObjectName(QStringLiteral("LensFlarePresetName"));
  name->setMaxLength(int(core::kLensFlarePresetNameLength));
  name->setText(matched ? text(matched->name) + QStringLiteral(" Custom") : QStringLiteral("My Lens Flare"));
  bind_attribute_help(name, QStringLiteral("effect.item.lens_flare.preset_name"));
  form->addRow(QStringLiteral("Name"), name);
  auto* category = new QComboBox(body);
  category->setObjectName(QStringLiteral("LensFlarePresetCategory"));
  for (const auto value : core::lens_flare_preset_categories) category->addItem(text(value));
  if (matched) category->setCurrentText(text(matched->category));
  bind_attribute_help(category, QStringLiteral("effect.item.lens_flare.preset_category"));
  form->addRow(QStringLiteral("Category"), category);
  auto* tags = new QLineEdit(body);
  tags->setObjectName(QStringLiteral("LensFlarePresetTags"));
  tags->setPlaceholderText(QStringLiteral("warm, streak, night"));
  bind_attribute_help(tags, QStringLiteral("effect.item.lens_flare.preset_tags"));
  form->addRow(QStringLiteral("Tags"), tags);
  auto* favorite = new QCheckBox(QStringLiteral("Favorite"), body);
  favorite->setObjectName(QStringLiteral("LensFlarePresetFavorite"));
  bind_attribute_help(favorite, QStringLiteral("effect.item.lens_flare.preset_favorite"));
  form->addRow(QString{}, favorite);
  dialog.add_body(body);
  dialog.set_initial_focus(name);
  dialog.add_cancel_button();
  auto* save = dialog.add_button(QStringLiteral("Save Preset"), 1, ProductDialog::ButtonRole::primary, u"bookmark-plus");
  save->setObjectName(QStringLiteral("LensFlarePresetSave"));
  dialog.set_default_button(save);
  if (dialog.exec() != 1) return {};
  core::LensFlarePreset preset;
  preset.name = name->text().trimmed().toStdString();
  preset.category = category->currentText().toStdString();
  for (const auto& tag : tags->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
    if (const auto trimmed = tag.trimmed(); !trimmed.isEmpty()) preset.tags.push_back(trimmed.toStdString());
  preset.values = core::capture_lens_flare_preset(settings);
  std::string created;
  if (const auto error = store.save(std::move(preset), favorite->isChecked(), &created); !error.isEmpty()) {
    failed(error);
    return {};
  }
  return created;
}
} // namespace vecto::ui::windows
