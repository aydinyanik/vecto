#include "lens_flare_preset_gallery.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "lens_flare_preset_store.hpp"
#include "product_dialog.hpp"
#include "swatch_chip_grid.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"

#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {
const QString kKeepKey = QStringLiteral("effects/lensFlarePresetKeep");
const QString kFilters = QStringLiteral("Vecto Lens Flare Presets (*.vflare)");
constexpr int kAll = 0, kFavorites = 1;

QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

QString detail(const core::LensFlarePreset& preset) {
  QStringList parts;
  for (const auto& tag : preset.tags) parts << text(tag);
  return parts.isEmpty() ? text(preset.category) : parts.join(QStringLiteral(" · "));
}

// Every word of the search must appear in the name, the category or a tag.
bool matches(const core::LensFlarePreset& preset, const QString& search) {
  QString haystack = text(preset.name) + QLatin1Char(' ') + text(preset.category);
  for (const auto& tag : preset.tags) haystack += QLatin1Char(' ') + text(tag);
  for (const auto& word : search.split(QLatin1Char(' '), Qt::SkipEmptyParts))
    if (!haystack.contains(word, Qt::CaseInsensitive)) return false;
  return true;
}
} // namespace

LensFlarePresetGallery::LensFlarePresetGallery(Callbacks callbacks, QWidget* parent)
    : QFrame(parent, Qt::Popup), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("LensFlarePresetGallery"));
  setAccessibleName(QStringLiteral("Lens Flare presets"));
  setAttribute(Qt::WA_StyledBackground);
  // Canonical Dark values; the shared theme adapter compiles them for every theme.
  set_themed_style_sheet(*this, QStringLiteral(
      "QFrame#LensFlarePresetGallery{background:#22231F;color:#C5C7C0;border:1px solid #484A43;border-radius:11px;}"
      "QLineEdit{background:#181916;color:#E3E3DD;border:0;border-radius:7px;padding:8px;}"
      "QLineEdit:focus{background:#30312B;}"
      "QScrollArea,QScrollArea>QWidget>QWidget{background:transparent;border:0;}"
      "QCheckBox,QLabel{color:#C5C7C0;background:transparent;}") + standard_scrollbar_theme());
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(10, 10, 10, 10);
  layout->setSpacing(8);

  auto* header = new QHBoxLayout;
  header->setSpacing(6);
  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("LensFlarePresetSearch"));
  search_->setPlaceholderText(QStringLiteral("Search presets, categories and tags"));
  search_->setAccessibleName(QStringLiteral("Search Lens Flare presets"));
  search_->setClearButtonEnabled(true);
  bind_attribute_help(search_, QStringLiteral("effect.item.lens_flare.preset_search"));
  search_->installEventFilter(this);
  connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
  header->addWidget(search_, 1);
  save_ = new QToolButton(this);
  save_->setObjectName(QStringLiteral("LensFlarePresetSaveCurrent"));
  set_icon_button(save_, u"bookmark-plus", QStringLiteral("Save as Preset…"), {16, 16});
  bind_attribute_help(save_, QStringLiteral("effect.item.lens_flare.save_preset"));
  connect(save_, &QToolButton::clicked, this, [this] {
    with_dialog([this] {
      if (!callbacks_.save) return;
      // The new preset shows selected under My Presets.
      if (auto created = callbacks_.save(); !created.empty()) {
        current_ = std::move(created);
        categories_->setCurrentIndex(categories_->count() - 1);
      }
    });
  });
  header->addWidget(save_);
  import_ = new QToolButton(this);
  import_->setObjectName(QStringLiteral("LensFlarePresetImport"));
  set_icon_button(import_, u"download", QStringLiteral("Import Presets…"), {16, 16});
  bind_attribute_help(import_, QStringLiteral("effect.item.lens_flare.preset_import"));
  connect(import_, &QToolButton::clicked, this, [this] {
    with_dialog([this] {
      const auto path = run_file_browser(this, {.mode = FileBrowserMode::open,
          .title = QStringLiteral("Import Lens Flare Presets"), .filters = kFilters});
      if (path.isEmpty()) return;
      std::vector<std::string> created;
      if (const auto error = LensFlarePresetStore::shared().import_file(path, &created); !error.isEmpty()) {
        callbacks_.failed(error);
        return;
      }
      if (!created.empty()) current_ = created.front();
      categories_->setCurrentIndex(categories_->count() - 1);
    });
  });
  header->addWidget(import_);
  layout->addLayout(header);

  categories_ = new QTabBar(this);
  categories_->setObjectName(QStringLiteral("LensFlarePresetCategories"));
  categories_->setAccessibleName(QStringLiteral("Lens Flare preset categories"));
  categories_->setExpanding(false);
  categories_->setDrawBase(false);
  categories_->setUsesScrollButtons(true);
  categories_->addTab(QStringLiteral("All"));
  categories_->addTab(QStringLiteral("Favorites"));
  // "Sun & Sky": a tab label's "&" marks a mnemonic, so it is doubled.
  for (const auto category : core::lens_flare_preset_categories)
    categories_->addTab(text(category).replace(QLatin1Char('&'), QStringLiteral("&&")));
  categories_->addTab(QStringLiteral("My Presets"));
  bind_attribute_help(categories_, QStringLiteral("effect.item.lens_flare.preset_categories"));
  connect(categories_, &QTabBar::currentChanged, this, [this] { rebuild(); });
  layout->addWidget(categories_);

  scroll_ = new QScrollArea(this);
  scroll_->setObjectName(QStringLiteral("LensFlarePresetScroll"));
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  grid_ = new SwatchChipGrid({
      .hovered = [this](int index) { hover(index); },
      .clicked = [this](int index, Qt::KeyboardModifiers) { select(index, false); },
      .activated = [this](int index) {
        select(index, false);
        apply(apply_mode());
      },
      .context = [this](int index, QPoint global) { context(index, global); },
      .dropped = {},
      .drag = {},
      .help = QStringLiteral("effect.item.lens_flare.preset_tile"),
      .starred = [this](int index) {
        if (const auto* p = preset(index)) {
          auto& store = LensFlarePresetStore::shared();
          if (const auto error = store.set_favorite(p->id, !store.favorite(p->id)); !error.isEmpty())
            callbacks_.failed(error);
        }
      }}, false, scroll_);
  grid_->setObjectName(QStringLiteral("LensFlarePresetGrid"));
  grid_->setAccessibleName(QStringLiteral("Lens Flare presets; hover to preview, double-click to apply"));
  grid_->setTileColumns(4);
  scroll_->setWidget(grid_);
  layout->addWidget(scroll_, 1);

  auto* footer = new QHBoxLayout;
  footer->setSpacing(6);
  keep_ = new QCheckBox(QStringLiteral("Keep my Light Source, animation and occluders"), this);
  keep_->setObjectName(QStringLiteral("LensFlarePresetKeep"));
  keep_->setChecked(QSettings().value(kKeepKey, true).toBool());
  bind_attribute_help(keep_, QStringLiteral("effect.item.lens_flare.preset_keep"));
  connect(keep_, &QCheckBox::toggled, this, [this](bool keep) {
    QSettings().setValue(kKeepKey, keep);
  });
  footer->addWidget(keep_, 1);
  add_ = new QPushButton(QStringLiteral("Add Its Elements"), this);
  add_->setObjectName(QStringLiteral("LensFlarePresetAddElements"));
  bind_attribute_help(add_, QStringLiteral("effect.item.lens_flare.preset_add_elements"));
  connect(add_, &QPushButton::clicked, this, [this] { apply(core::LensFlarePresetMode::merge); });
  footer->addWidget(add_);
  apply_ = new QPushButton(QStringLiteral("Apply"), this);
  apply_->setObjectName(QStringLiteral("LensFlarePresetApply"));
  apply_->setDefault(true);
  bind_attribute_help(apply_, QStringLiteral("effect.item.lens_flare.preset_apply"));
  connect(apply_, &QPushButton::clicked, this, [this] { apply(apply_mode()); });
  footer->addWidget(apply_);
  layout->addLayout(footer);

  LensFlarePresetStore::shared().subscribe(this, [this] {
    if (isVisible()) rebuild();
  });
}

void LensFlarePresetGallery::open(QWidget& anchor, const std::string& current) {
  anchor_ = &anchor;
  if (!reopening_) {
    // A fresh open lists every preset; a reopen after a dialog keeps the view.
    current_ = current;
    const QSignalBlocker block(categories_);
    categories_->setCurrentIndex(kAll);
  }
  previewing_ = false;
  {
    const QSignalBlocker block(search_);
    search_->clear();
  }
  rebuild();
  const auto available = anchor.screen()->availableGeometry().adjusted(8, 8, -8, -8);
  const QSize extent(std::min(700, available.width()), std::min(640, available.height()));
  QPoint origin = anchor.mapToGlobal(QPoint(0, anchor.height() + 4));
  origin.setX(std::clamp(origin.x(), available.left(), available.right() - extent.width() + 1));
  origin.setY(std::clamp(origin.y(), available.top(), available.bottom() - extent.height() + 1));
  setGeometry(QRect(origin, extent));
  show();
  raise();
  activateWindow();
  search_->setFocus();
  // After the popup's first layout, so the tile geometry is final.
  QTimer::singleShot(0, this, [this] {
    const auto found = std::ranges::find(shown_, current_);
    if (found != shown_.end()) ensure_visible(int(found - shown_.begin()));
  });
}

const core::LensFlarePreset* LensFlarePresetGallery::preset(int index) const {
  if (index < 0 || std::size_t(index) >= shown_.size()) return nullptr;
  return LensFlarePresetStore::shared().find(shown_[std::size_t(index)]);
}

core::LensFlarePresetMode LensFlarePresetGallery::apply_mode() const {
  return keep_->isChecked() ? core::LensFlarePresetMode::keep : core::LensFlarePresetMode::replace;
}

void LensFlarePresetGallery::rebuild() {
  auto& store = LensFlarePresetStore::shared();
  const int tab = categories_->currentIndex();
  const auto search = search_->text().trimmed();
  shown_.clear();
  std::vector<SwatchChip> chips;
  for (const auto* p : store.presets()) {
    const bool category = tab == kAll || (tab == kFavorites && store.favorite(p->id)) ||
        (tab == categories_->count() - 1 && !p->builtin) ||
        (tab > kFavorites && tab < categories_->count() - 1 &&
         core::lens_flare_preset_categories[std::size_t(tab - kFavorites - 1)] == p->category);
    if (!category || !matches(*p, search)) continue;
    SwatchChip chip;
    chip.source = SwatchChip::Source::resource;
    chip.name = text(p->name);
    chip.detail = detail(*p);
    chip.starred = store.favorite(p->id);
    chip.selected = p->id == current_;
    const auto id = p->id;
    chip.thumbnail = LensFlarePresetThumbnails::shared().request(*p, QSize(320, 180), grid_,
        [this, id](const QImage& image) {
          const auto found = std::ranges::find(shown_, id);
          if (found != shown_.end()) grid_->setThumbnail(int(found - shown_.begin()), image);
        });
    shown_.push_back(p->id);
    chips.push_back(std::move(chip));
  }
  grid_->setChips(std::move(chips), false, true);
  const auto* current = store.find(current_);
  apply_->setText(current ? QStringLiteral("Apply %1").arg(text(current->name)) : QStringLiteral("Apply"));
  apply_->setEnabled(current);
  add_->setEnabled(current);
}

void LensFlarePresetGallery::select(int index, bool preview) {
  const auto* p = preset(index);
  if (!p) return;
  current_ = p->id;
  auto chips = grid_->chips();
  for (std::size_t i = 0; i < chips.size(); ++i) chips[i].selected = int(i) == index;
  grid_->setChips(std::move(chips), false, true);
  apply_->setText(QStringLiteral("Apply %1").arg(text(p->name)));
  apply_->setEnabled(true);
  add_->setEnabled(true);
  ensure_visible(index);
  if (preview && callbacks_.preview) {
    previewing_ = true;
    callbacks_.preview(*p, apply_mode());
  }
}

void LensFlarePresetGallery::hover(int index) {
  if (const auto* p = preset(index)) {
    previewing_ = true;
    if (callbacks_.preview) callbacks_.preview(*p, apply_mode());
    return;
  }
  if (previewing_ && callbacks_.restore) callbacks_.restore();
  previewing_ = false;
}

void LensFlarePresetGallery::apply(core::LensFlarePresetMode mode) {
  const auto* p = LensFlarePresetStore::shared().find(current_);
  if (!p) return;
  const auto chosen = *p;
  hide();
  if (callbacks_.apply) callbacks_.apply(chosen, mode);
}

void LensFlarePresetGallery::ensure_visible(int index) {
  if (index < 0 || std::size_t(index) >= shown_.size()) return;
  const auto rect = grid_->chipRect(index);
  scroll_->ensureVisible(rect.center().x(), rect.center().y(), 0, rect.height() / 2 + 8);
}

void LensFlarePresetGallery::with_dialog(const std::function<void()>& dialog) {
  const QPointer<QWidget> anchor = anchor_;
  hide();
  dialog();
  reopening_ = true;
  if (anchor) open(*anchor, current_);
  reopening_ = false;
}

void LensFlarePresetGallery::context(int index, QPoint global) {
  const auto* p = preset(index);
  if (!p) return;
  select(index, false);
  const auto id = p->id;
  const bool user = !p->builtin;
  auto& store = LensFlarePresetStore::shared();
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("LensFlarePresetMenu"));
  menu.addAction(QStringLiteral("Apply"), this, [this] { apply(apply_mode()); });
  menu.addAction(QStringLiteral("Add Its Elements"), this, [this] { apply(core::LensFlarePresetMode::merge); });
  menu.addSeparator();
  menu.addAction(store.favorite(id) ? QStringLiteral("Remove from Favorites") : QStringLiteral("Add to Favorites"),
      this, [this, id] {
        auto& presets = LensFlarePresetStore::shared();
        if (const auto error = presets.set_favorite(id, !presets.favorite(id)); !error.isEmpty())
          callbacks_.failed(error);
      });
  menu.addAction(QStringLiteral("Duplicate"), this, [this, id] {
    std::string created;
    if (const auto error = LensFlarePresetStore::shared().duplicate(id, &created); !error.isEmpty())
      callbacks_.failed(error);
    else
      current_ = created;
    rebuild();
  });
  if (user) {
    menu.addAction(QStringLiteral("Rename…"), this, [this, id] {
      with_dialog([this, id] {
        const auto* target = LensFlarePresetStore::shared().find(id);
        if (!target) return;
        const auto name = prompt_text(this, QStringLiteral("Rename Preset"), QStringLiteral("Name"),
            text(target->name), QStringLiteral("Rename"), QStringLiteral("LensFlarePresetRename"));
        if (!name || name->trimmed().isEmpty()) return;
        if (const auto error = LensFlarePresetStore::shared().rename(id, name->trimmed().toStdString());
            !error.isEmpty())
          callbacks_.failed(error);
      });
    });
    menu.addAction(QStringLiteral("Delete…"), this, [this, id] {
      with_dialog([this, id] {
        const auto* target = LensFlarePresetStore::shared().find(id);
        if (!target || !confirm_action(this, QStringLiteral("Delete Preset"),
                QStringLiteral("Delete “%1” from My Presets? FX already using it keep their look.")
                    .arg(text(target->name)),
                QStringLiteral("Delete"), ProductDialog::ButtonRole::destructive,
                QStringLiteral("LensFlarePresetDelete")))
          return;
        if (const auto error = LensFlarePresetStore::shared().remove(id); !error.isEmpty()) callbacks_.failed(error);
        else current_.clear();
      });
    });
  }
  menu.addSeparator();
  menu.addAction(QStringLiteral("Export…"), this, [this, id] {
    with_dialog([this, id] {
      const auto* target = LensFlarePresetStore::shared().find(id);
      if (!target) return;
      auto path = run_file_browser(this, {.mode = FileBrowserMode::save,
          .title = QStringLiteral("Export Lens Flare Preset"), .filters = kFilters,
          .suggested_name = text(target->name) + QStringLiteral(".vflare")});
      if (path.isEmpty()) return;
      if (!path.endsWith(QStringLiteral(".vflare"), Qt::CaseInsensitive)) path += QStringLiteral(".vflare");
      if (const auto error = LensFlarePresetStore::shared().export_file({id}, path); !error.isEmpty())
        callbacks_.failed(error);
    });
  });
  menu.exec(global);
}

void LensFlarePresetGallery::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) {
    hide();
    event->accept();
    return;
  }
  QFrame::keyPressEvent(event);
}

bool LensFlarePresetGallery::eventFilter(QObject* watched, QEvent* event) {
  if (watched == search_ && event->type() == QEvent::KeyPress) {
    const auto* key = static_cast<QKeyEvent*>(event);
    const int count = int(shown_.size());
    const auto found = std::ranges::find(shown_, current_);
    const int at = found == shown_.end() ? -1 : int(found - shown_.begin());
    int columns = 1;
    while (columns < count && grid_->chipRect(columns).top() == grid_->chipRect(0).top()) ++columns;
    int next = -2;
    switch (key->key()) {
      case Qt::Key_Escape:
        hide();
        return true;
      case Qt::Key_Return:
      case Qt::Key_Enter:
        apply(apply_mode());
        return true;
      // Left and Right edit the search text while it has any.
      case Qt::Key_Right: next = search_->text().isEmpty() ? at + 1 : -2; break;
      case Qt::Key_Left: next = search_->text().isEmpty() ? at - 1 : -2; break;
      case Qt::Key_Down: next = at < 0 ? 0 : at + columns; break;
      case Qt::Key_Up: next = at - columns; break;
      default: break;
    }
    if (next != -2) {
      if (count > 0) select(std::clamp(next, 0, count - 1), true);
      return true;
    }
  }
  return QFrame::eventFilter(watched, event);
}

void LensFlarePresetGallery::hideEvent(QHideEvent* event) {
  if (previewing_ && callbacks_.restore) callbacks_.restore();
  previewing_ = false;
  QFrame::hideEvent(event);
}
} // namespace vecto::ui::windows
