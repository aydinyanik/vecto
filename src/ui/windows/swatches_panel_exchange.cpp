// SWATCH-003 Swatches panel exchange: ASE import/export, swatch copy/paste between
// documents, user library sections, use, Update from/Save to Library, and
// read-only built-in preset library sections.
#include "swatches_panel.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "file_browser_dialog.hpp"
#include "swatch_link_ui.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/swatch_exchange.hpp"
#include "vecto/core/swatch_presets.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QStandardPaths>
#include <QtGui/QClipboard>
#include <QtGui/QColor>
#include <QtGui/QFont>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollArea>
#include <QtCore/QTimer>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr auto kSwatchClipboardMime = "application/x-vecto-swatches";
const QString kPresetPrefix = QStringLiteral("preset:");
QString library_name(const std::filesystem::path& file) {
  return QString::fromStdString(core::swatch_library_name(file));
}

bool is_preset(const QString& library) { return library.startsWith(kPresetPrefix); }
QString preset_name(const QString& library) { return library.mid(kPresetPrefix.size()); }
// Library label for collapse state and transfer naming.
QString library_label(const QString& library) {
  return is_preset(library) ? preset_name(library) : library_name(std::filesystem::path(library.toStdWString()));
}

QString utf8(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

}  // namespace

std::filesystem::path swatch_library_directory() {
  const auto override = qEnvironmentVariable("VECTO_SWATCH_LIBRARY_PATH");
  if (!override.isEmpty()) return std::filesystem::path(override.toStdWString());
  return std::filesystem::path(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation).toStdWString()) /
         L"swatch-libraries";
}

QString SwatchesPanel::documentLabel() const {
  const auto label = callbacks_.document_label ? callbacks_.document_label() : QString{};
  return label.isEmpty() ? QStringLiteral("Untitled.vecto") : label;
}

const core::Document* SwatchesPanel::libraryDocument(const QString& file) const {
  auto& cached = libraries_[file];
  if (is_preset(file)) {
    if (!cached.document)
      cached = {{}, std::make_shared<core::Document>(core::build_swatch_preset(preset_name(file).toStdString()))};
    return cached.document.get();
  }
  const std::filesystem::path path(file.toStdWString());
  std::error_code error;
  const auto written = std::filesystem::last_write_time(path, error);
  if (!cached.document || cached.written != written) {
    auto document = std::make_shared<core::Document>();
    if (!core::read_swatch_library(path, *document).ok) { libraries_.erase(file); return nullptr; }
    cached = {written, std::move(document)};
  }
  return cached.document.get();
}

std::vector<std::pair<QString, QString>> SwatchesPanel::libraryKeys() const {
  std::vector<std::pair<QString, QString>> keys;
  for (const auto& path : core::swatch_library_files(swatch_library_directory()))
    keys.emplace_back(QString::fromStdWString(path.wstring()), library_name(path));
  for (const auto& preset : core::swatch_presets())
    keys.emplace_back(kPresetPrefix + utf8(preset.name), utf8(preset.name));
  return keys;
}

void SwatchesPanel::appendLibrarySections(std::vector<Section>& sections) const {
  const double frame = editor_.timeline.current_frame();
  for (const auto& [file, title] : libraryKeys()) {
    Section section{Section::Kind::library, {}, title, {}, file};
    const auto* library = libraryDocument(file);
    if (library)
      for (const auto& swatch : library->swatches.swatches().swatches) {
        auto stops = swatch.kind == core::SwatchKind::gradient
            ? core::sampled_gradient_swatch_stops(*library, swatch.id, frame).value_or(swatch.stops)
            : std::vector<core::GradientStop>{};
        const auto color = stops.empty() ? core::sampled_swatch_color(*library, swatch.id, frame).value_or(swatch.color)
                                         : stops.front().color;
        const auto display = swatch_display_name(swatch);
        if (!matchesFilter(display, color, stops)) continue;
        if (stops.empty() ? !options_.library_solid : !options_.library_gradient) continue;
        const bool animated = std::ranges::any_of(library->base_animation_tracks(), [&](const core::AnimationTrack& track) {
          return track.owner == swatch.id;
        });
        const bool marked = marked_ && marked_->library == file && marked_->swatch == swatch.id;
        section.chips.push_back({SwatchChip::Source::swatch, swatch.id, color, display, swatch.type, animated,
                                 false, marked, 0, std::move(stops)});
      }
    sections.push_back(std::move(section));
  }
}

void SwatchesPanel::refreshLibraryCombo() {
  // {label, key}; an empty key is a disabled category heading.
  std::vector<std::pair<QString, QString>> items;
  const auto files = core::swatch_library_files(swatch_library_directory());
  if (!files.empty()) items.emplace_back(QStringLiteral("My Libraries"), QString{});
  for (const auto& path : files) items.emplace_back(library_name(path), QString::fromStdWString(path.wstring()));
  std::string_view category;
  for (const auto& preset : core::swatch_presets()) {
    if (preset.category != category) items.emplace_back(utf8(category = preset.category), QString{});
    items.emplace_back(utf8(preset.name), kPresetPrefix + utf8(preset.name));
  }
  bool same = library_combo_->count() == static_cast<int>(items.size());
  for (int i = 0; same && i < library_combo_->count(); ++i)
    same = library_combo_->itemText(i) == items[static_cast<std::size_t>(i)].first;
  if (!same) {
    library_combo_->clear();
    for (std::size_t i = 0; i < items.size(); ++i) {
      const auto& [label, key] = items[i];
      const bool heading = key.isEmpty();
      library_combo_->addItem(label, heading ? QVariant{} : QVariant(key));
      if (!heading) continue;
      const int row = library_combo_->count() - 1;
      library_combo_->setItemData(row, 0, Qt::UserRole - 1);  // Disabled, unselectable heading.
      library_combo_->setItemData(row, QColor(0x9A, 0x9D, 0x95), Qt::ForegroundRole);
      auto font = library_combo_->font(); font.setBold(true);
      library_combo_->setItemData(row, font, Qt::FontRole);
    }
  }
}

void SwatchesPanel::jumpToLibrary(const QString& library) {
  if (library.isEmpty() || !scroll_) return;
  for (int i = 0; i < sections_layout_->count(); ++i)
    if (auto* header = sections_layout_->itemAt(i)->widget();
        header && header->property("swatchLibrary").toString() == library) {
      content_->adjustSize();
      scroll_->verticalScrollBar()->setValue(header->y());
      return;
    }
}

// The selector names the library at the top of the scrolled list.
void SwatchesPanel::followLibraryScroll() {
  if (!scroll_ || !library_combo_) return;
  const int top = scroll_->verticalScrollBar()->value();
  QString current;
  for (int i = 0; i < sections_layout_->count(); ++i) {
    auto* header = sections_layout_->itemAt(i)->widget();
    if (!header || header->objectName() != QStringLiteral("SwatchLibraryHeader")) continue;
    // At the top of the list the first section is current, even before layout.
    if (!current.isEmpty() && (top <= 0 || header->y() > top + 4)) break;
    current = header->property("swatchLibrary").toString();
  }
  const int index = library_combo_->findData(current);
  if (index < 0 || index == library_combo_->currentIndex()) return;
  const QSignalBlocker blocker(library_combo_);
  library_combo_->setCurrentIndex(index);
}

namespace {
// Value identity for Show Preset: a solid color's hex, or a gradient's stop hexes.
std::string value_key(core::Color color, const std::vector<core::GradientStop>& stops) {
  if (stops.empty()) return core::color_hex(color);
  std::string key;
  for (const auto& stop : stops) key += core::color_hex(stop.color);
  return key;
}
}  // namespace

std::optional<SwatchesPanel::LibraryOrigin> SwatchesPanel::libraryOrigin(const SwatchChip& chip) const {
  const auto& document = editor_.session.document();
  const auto key = value_key(chip.color, chip.stops);
  const auto find_in = [&](const QString& library, auto&& accept) -> std::optional<LibraryOrigin> {
    const auto* source = libraryDocument(library);
    if (!source) return std::nullopt;
    for (const auto& swatch : source->swatches.swatches().swatches)
      if (accept(swatch)) return LibraryOrigin{library, swatch.id, is_preset(library)};
    return std::nullopt;
  };
  const auto same_value = [&](const core::SwatchIntent& swatch) {
    return value_key(swatch.color, swatch.kind == core::SwatchKind::gradient ? swatch.stops
                                                                             : std::vector<core::GradientStop>{}) == key;
  };
  const auto keys = libraryKeys();
  if (const auto* swatch = chip.source == SwatchChip::Source::swatch ? document.swatches.find_swatch(chip.id) : nullptr) {
    // A user library swatch remembers its library and swatch.
    if (swatch->source)
      for (const auto& [library, title] : keys)
        if (!is_preset(library) && title.toStdString() == swatch->source->library)
          if (auto found = find_in(library, [&](const core::SwatchIntent& item) { return item.id == swatch->source->swatch; }))
            return found;
    // A preset swatch lands in a group named after its preset.
    const auto& groups = document.swatches.swatches().groups;
    const auto group = std::ranges::find(groups, swatch->group, &core::SwatchGroupIntent::id);
    if (!swatch->group.empty() && group != groups.end())
      for (const auto& [library, title] : keys)
        if (title.toStdString() == group->name)
          if (auto found = find_in(library, [&](const core::SwatchIntent& item) {
                return same_value(item) || item.name == swatch->name;
              }))
            return found;
  }
  for (const auto& [library, title] : keys)
    if (auto found = find_in(library, same_value)) return found;
  return std::nullopt;
}

void SwatchesPanel::showLibraryOrigin(const LibraryOrigin& origin) {
  // The chip must be listed: no search, and its kind shown by Solid | Gradient.
  if (!search_->text().isEmpty()) search_->clear();
  if (const auto* library = libraryDocument(origin.library))
    if (const auto* swatch = library->swatches.find_swatch(origin.swatch)) {
      const bool gradient = swatch->kind == core::SwatchKind::gradient;
      if (gradient ? !options_.library_gradient : !options_.library_solid)
        setLibraryKinds(options_.library_solid || !gradient, options_.library_gradient || gradient);
    }
  marked_ = origin;
  dirty_ = true;
  rebuild();
  // After the new chips are laid out: the preset's name at the top, its chip in view.
  QTimer::singleShot(0, this, [this, origin] {
    jumpToLibrary(origin.library);
    for (std::size_t i = 0; i < shown_.size() && i < grids_.size(); ++i) {
      if (shown_[i].kind != Section::Kind::library || shown_[i].library != origin.library || !grids_[i]) continue;
      const auto& chips = shown_[i].chips;
      const auto chip = std::ranges::find(chips, origin.swatch, &SwatchChip::id);
      if (chip == chips.end()) break;
      const auto rect = grids_[i]->chipRect(static_cast<int>(chip - chips.begin()));
      const auto center = grids_[i]->mapTo(content_, rect.center());
      scroll_->ensureVisible(center.x(), center.y(), 0, rect.height());
      break;
    }
  });
}

// Library gradients preview as a click would use them: imported and applied
// inside the preview transaction, which cancelPreview() discards.
void SwatchesPanel::previewLibraryChip(const Section& section, int index) {
  const auto& chip = section.chips[static_cast<std::size_t>(index)];
  const std::optional<std::pair<int, std::string>> key = std::pair{-1, chip.id.text()};
  if (key == hovered_) return;
  cancelPreview();
  if (inkActive() || editor_.session.transaction_active() || !isVisible() || targetAddresses(false).empty()) return;
  const auto* library = libraryDocument(section.library);
  if (!library || !editor_.session.begin_transaction("Preview Swatch").ok) return;
  hovered_ = key;
  core::SwatchTransfer transfer;
  const auto imported = editor_.swatches.import_swatches(*library, {chip.id}, library_label(section.library).toStdString(),
                                                {}, "Preview Swatch", &transfer);
  const auto used = transfer.target_of(chip.id);
  if (!imported.ok || !used || !applySwatch(*used, false).ok) { cancelPreview(); return; }
  if (callbacks_.preview) callbacks_.preview();
}

void SwatchesPanel::buildExchangeMenu(QMenu& menu) {
  menu.addAction(QStringLiteral("Import ASE…"), this, [this] { importAse(); })
      ->setObjectName(QStringLiteral("SwatchImportAse"));
  auto* exporting = menu.addAction(QStringLiteral("Export ASE…"), this, [this] { exportAse(); });
  exporting->setObjectName(QStringLiteral("SwatchExportAse"));
  exporting->setEnabled(!editor_.session.document().swatches.swatches().swatches.empty());
  const auto* mime = QApplication::clipboard()->mimeData();
  auto* paste = menu.addAction(QStringLiteral("Paste Swatches"), this, [this] { pasteSwatches(); });
  paste->setObjectName(QStringLiteral("SwatchPaste"));
  paste->setEnabled(mime && mime->hasFormat(QString::fromLatin1(kSwatchClipboardMime)));
  menu.addSeparator();
  auto* libraries = menu.addMenu(QStringLiteral("Libraries"));
  libraries->setObjectName(QStringLiteral("SwatchLibrariesMenu"));
  appendLibraryActions(*libraries, selected_);
}

// Add to Library ›, Update from Library and Save to Library for `swatches`.
void SwatchesPanel::appendLibraryActions(QMenu& menu, const std::vector<core::Uuid>& swatches) {
  const auto directory = swatch_library_directory();
  auto* add = menu.addMenu(QStringLiteral("Add to Library"));
  add->setObjectName(QStringLiteral("SwatchAddToLibrary"));
  add->setEnabled(!swatches.empty());
  const auto add_to = [this, swatches](const std::filesystem::path& file) {
    report(editor_.swatches.add_swatches_to_library(swatches, file, documentLabel().toStdString()));
  };
  for (const auto& path : core::swatch_library_files(directory))
    add->addAction(library_name(path), this, [add_to, path] { add_to(path); });
  add->addSeparator();
  add->addAction(QStringLiteral("New Library…"), this, [this, add_to, directory] {
    const auto name = askName(QStringLiteral("New Library"), QStringLiteral("My Swatches"));
    if (name.isEmpty()) return;
    add_to(directory / std::filesystem::path(name.toStdWString() + L".vectoswatches"));
  });
  const bool sourced = std::ranges::any_of(swatches, [&](const core::Uuid& id) {
    const auto* swatch = editor_.session.document().swatches.find_swatch(id);
    return swatch && swatch->source;
  });
  auto* update = menu.addAction(QStringLiteral("Update from Library"), this, [this, swatches, directory] {
    report(editor_.swatches.update_swatches_from_library(swatches, directory));
  });
  update->setObjectName(QStringLiteral("SwatchUpdateFromLibrary"));
  update->setEnabled(sourced);
  auto* save = menu.addAction(QStringLiteral("Save to Library"), this, [this, swatches, directory] {
    report(editor_.swatches.save_swatches_to_library(swatches, directory));
  });
  save->setObjectName(QStringLiteral("SwatchSaveToLibrary"));
  save->setEnabled(sourced);
}

void SwatchesPanel::importAse() {
  const auto file = run_file_browser(this, {.mode = FileBrowserMode::open, .title = QStringLiteral("Import ASE"),
                                            .filters = QStringLiteral("Adobe Swatch Exchange (*.ase)")});
  if (file.isEmpty()) return;
  QFile input(file);
  if (!input.open(QIODevice::ReadOnly)) { report({false, "Cannot read " + file.toStdString()}); return; }
  const auto bytes = input.readAll();
  std::string error;
  const auto decoded = core::decode_ase(
      {reinterpret_cast<const std::uint8_t*>(bytes.constData()), static_cast<std::size_t>(bytes.size())}, error);
  if (!decoded) { report({false, "Import ASE failed: " + error}); return; }
  auto result = editor_.swatches.import_swatches(decoded->swatches, {}, QFileInfo(file).fileName().toStdString(), {},
                                        "Import ASE");
  if (result.ok && decoded->gray_converted)
    result.message += " · " + std::to_string(decoded->gray_converted) + " Gray converted to RGB";
  report(result);
}

void SwatchesPanel::exportAse() {
  const auto file = run_file_browser(this, {.mode = FileBrowserMode::save, .title = QStringLiteral("Export ASE"),
      .filters = QStringLiteral("Adobe Swatch Exchange (*.ase)"),
      .suggested_name = QFileInfo(documentLabel()).completeBaseName() + QStringLiteral(".ase")});
  if (file.isEmpty()) return;
  const auto encoded = core::encode_ase(editor_.session.document());
  if (!encoded.error.empty()) {
    report({false, encoded.error});
    return;
  }
  QFile output(file);
  if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
      output.write(reinterpret_cast<const char*>(encoded.bytes.data()), static_cast<qint64>(encoded.bytes.size())) !=
          static_cast<qint64>(encoded.bytes.size())) {
    report({false, "Cannot write " + file.toStdString()});
    return;
  }
  const auto spots = static_cast<std::size_t>(std::ranges::count(editor_.session.document().swatches.swatches().swatches,
      core::SwatchType::spot, &core::SwatchIntent::type));
  if (callbacks_.failed) callbacks_.failed(QString::fromStdString(core::ase_export_summary(encoded, spots)));
}

void SwatchesPanel::copySwatches(const std::vector<core::Uuid>& swatches) {
  auto scratch = core::Document::make_new();
  (void)core::transfer_swatches(editor_.session.document(), scratch, swatches, {});
  auto* mime = new QMimeData;
  mime->setData(QString::fromLatin1(kSwatchClipboardMime),
                (documentLabel() + QLatin1Char('\n')).toUtf8() + QByteArray::fromStdString(core::DocumentCodec::encode(scratch)));
  QStringList names;
  for (const auto& swatch : scratch.swatches.swatches().swatches) names.push_back(QString::fromStdString(swatch.name));
  mime->setText(names.join(QLatin1Char('\n')));
  QApplication::clipboard()->setMimeData(mime);
}

void SwatchesPanel::pasteSwatches() {
  const auto* mime = QApplication::clipboard()->mimeData();
  if (!mime || !mime->hasFormat(QString::fromLatin1(kSwatchClipboardMime))) return;
  const auto payload = mime->data(QString::fromLatin1(kSwatchClipboardMime));
  const auto newline = payload.indexOf('\n');
  core::Document source;
  if (newline < 0 || !core::DocumentCodec::decode(payload.mid(newline + 1).toStdString(), source).ok) {
    report({false, "Clipboard swatches are unreadable"});
    return;
  }
  report(editor_.swatches.import_swatches(source, {}, payload.left(newline).toStdString(), {}, "Paste Swatches"));
}

core::ActionResult SwatchesPanel::importLibrarySwatch(const Section& section, const core::Uuid& swatch,
                                                      core::SwatchTransfer& transfer) {
  const auto* library = libraryDocument(section.library);
  if (!library) return {false, "The swatch library is unavailable"};
  const bool preset = is_preset(section.library);
  const auto name = library_label(section.library).toStdString();
  // Presets are read-only and record no library origin.
  const auto label = preset ? name : name + core::kSwatchLibraryExtension.data();
  const auto origin = preset ? std::string{} : name;
  return editor_.swatches.import_swatches(*library, {swatch}, label, origin, "Use Library Swatch", &transfer);
}

const SwatchesPanel::Section* SwatchesPanel::librarySectionOf(const core::Uuid& swatch) const {
  for (const auto& section : shown_) {
    if (section.kind != Section::Kind::library) continue;
    if (std::ranges::find(section.chips, swatch, &SwatchChip::id) != section.chips.end()) return &section;
  }
  return nullptr;
}

void SwatchesPanel::libraryChipClicked(const Section& section, int index, Qt::KeyboardModifiers modifiers) {
  if (index < 0 || index >= static_cast<int>(section.chips.size())) return;
  cancelPreview(false);
  marked_.reset();
  if (!libraryDocument(section.library)) return;
  const auto chip = section.chips[static_cast<std::size_t>(index)];
  if (toggleColorSet(chip, modifiers, false)) return;
  // While painting, a library color only becomes the brush color: it is not
  // copied into the document (it stays unlinked, like a Plain swatch).
  if (inkActive()) { report(useAsInk(chip, false)); rebuild(); return; }
  const bool apply = !targetAddresses(false).empty();
  // Use copies the library swatch into the document (global stays global); with
  // targets it then applies, all in one undo record.
  if (apply && !editor_.session.begin_transaction("Use Library Swatch").ok) return;
  core::SwatchTransfer transfer;
  auto result = importLibrarySwatch(section, chip.id, transfer);
  const auto used = transfer.target_of(chip.id);
  if (apply) {
    if (result.ok && used) result = applySwatch(*used, modifiers.testFlag(Qt::AltModifier));
    if (!result.ok) (void)editor_.session.cancel_transaction();
    else if (auto commit = editor_.session.commit_transaction(); !commit.ok) result = commit;
  }
  if (result.ok && used) {
    auto imported = chip;
    imported.id = *used;
    (void)useAsInk(imported, true);
  }
  report(result);
}

void SwatchesPanel::libraryChipContext(const Section& section, int index, QPoint global) {
  if (index < 0 || index >= static_cast<int>(section.chips.size())) return;
  cancelPreview();
  const auto id = section.chips[static_cast<std::size_t>(index)].id;
  const auto file = std::filesystem::path(section.library.toStdWString());
  const bool preset = is_preset(section.library);
  const auto name = library_label(section.library).toStdString();
  const auto label = preset ? name : name + core::kSwatchLibraryExtension.data();
  const auto origin = preset ? std::string{} : name;
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("SwatchLibraryContextMenu"));
  appendColorActions(menu, section.chips[static_cast<std::size_t>(index)], true);
  menu.addAction(QStringLiteral("Add to Document"), this, [this, id, section, label, origin] {
    if (const auto* library = libraryDocument(section.library))
      report(editor_.swatches.import_swatches(*library, {id}, label, origin, "Use Library Swatch"));
  })->setObjectName(QStringLiteral("SwatchLibraryUse"));
  if (preset) {
    menu.addAction(QStringLiteral("Add All to Document"), this, [this, section, label] {
      if (const auto* library = libraryDocument(section.library))
        report(editor_.swatches.import_swatches(*library, {}, label, {}, "Add Preset Swatches"));
    })->setObjectName(QStringLiteral("SwatchPresetUseAll"));
    menu.exec(global);
    return;
  }
  menu.addSeparator();
  menu.addAction(QStringLiteral("Remove from Library"), this, [this, id, file] {
    report(editor_.swatches.remove_library_swatches(file, {id}));
  })->setObjectName(QStringLiteral("SwatchLibraryRemove"));
  menu.exec(global);
}

}  // namespace vecto::ui::windows
