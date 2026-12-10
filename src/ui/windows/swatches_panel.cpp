#include "swatches_panel.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "attribute_help.hpp"
#include "color_picker_animation_bindings.hpp"
#include "color_picker_support.hpp"
#include "swatch_drop.hpp"
#include "swatch_gradient_editor.hpp"
#include "swatch_link_ui.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "vecto/application/color_picker.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QSettings>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDockWidget>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "vecto/core/swatch_exchange.hpp"

namespace vecto::ui::windows {

SwatchesPanel::SwatchesPanel(core::EditorServices& editor, Callbacks callbacks, QWidget* parent)
  : QWidget(parent), editor_(editor), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("SwatchesPanel"));
  setAcceptDrops(true);
  // Releasing a color control's sample drag over this panel creates a swatch.
  swatch_sampling_hooks().swatches_panel_at = [self = QPointer<SwatchesPanel>(this)](QPoint global) {
    const auto* widget = QApplication::widgetAt(global);
    return self && self->isVisible() && widget && (widget == self || self->isAncestorOf(widget));
  };
  // Library chips drag onto canvases and ramps; drop handlers resolve them through the panel.
  swatch_sampling_hooks().library_of_swatch = [self = QPointer<SwatchesPanel>(this)](const core::Uuid& swatch) {
    const auto* section = self ? self->librarySectionOf(swatch) : nullptr;
    return section ? self->libraryDocument(section->library) : nullptr;
  };
  swatch_sampling_hooks().use_library_swatch = [self = QPointer<SwatchesPanel>(this)](const core::Uuid& swatch)
      -> std::optional<core::Uuid> {
    const auto* section = self ? self->librarySectionOf(swatch) : nullptr;
    if (!section) return std::nullopt;
    core::SwatchTransfer transfer;
    if (!self->importLibrarySwatch(*section, swatch, transfer).ok) return std::nullopt;
    return transfer.target_of(swatch);
  };
  loadOptions();
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 4, 6, 4); layout->setSpacing(4);
  auto* header = new QHBoxLayout; header->setSpacing(4); layout->addLayout(header);
  search_ = new QLineEdit(this);
  search_->setObjectName(QStringLiteral("SwatchSearch"));
  search_->setPlaceholderText(QStringLiteral("Name, hex or color…"));
  search_->addAction(ui_icon(u"search", {16, 16}), QLineEdit::LeadingPosition);
  search_->setClearButtonEnabled(true);
  search_->setAccessibleName(QStringLiteral("Filter swatches"));
  bind_attribute_help(search_, QStringLiteral("SwatchSearch"));
  header->addWidget(search_, 1);
  menu_button_ = new QToolButton(this);
  menu_button_->setObjectName(QStringLiteral("SwatchMenuButton"));
  menu_button_->setText(QStringLiteral("☰"));
  menu_button_->setToolTip(QStringLiteral("Swatches menu"));
  menu_button_->setAccessibleName(menu_button_->toolTip());
  menu_button_->setPopupMode(QToolButton::InstantPopup);
  menu_button_->setProperty("lucideMenuButton", true);  // No menu chevron.
  auto* menu = new QMenu(menu_button_);
  menu->setObjectName(QStringLiteral("SwatchMenu"));
  connect(menu, &QMenu::aboutToShow, this, [this, menu] { menu->clear(); buildMenu(*menu); });
  menu_button_->setMenu(menu);
  header->addWidget(menu_button_);
  connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) {
    color_query_ = parse_color_query(text.trimmed());
    marked_.reset();
    dirty_ = true;
    rebuild();
  });

  const auto make_scroll = [this](const QString& name, QWidget*& content, QVBoxLayout*& sections) {
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(name);
    scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(standard_scrollbar_theme());
    content = new QWidget(scroll);
    sections = new QVBoxLayout(content);
    sections->setContentsMargins(0, 0, 0, 0); sections->setSpacing(2);
    scroll->setWidget(content);
    return scroll;
  };
  // The document's colors stay in view while the libraries scroll below them.
  pinned_scroll_ = make_scroll(QStringLiteral("SwatchPinnedScroll"), pinned_content_, pinned_layout_);
  pinned_content_->setObjectName(QStringLiteral("SwatchDocumentSections"));
  layout->addWidget(pinned_scroll_);

  library_combo_ = new QComboBox(this);
  library_combo_->setObjectName(QStringLiteral("SwatchLibrarySelector"));
  library_combo_->setAccessibleName(QStringLiteral("Jump to swatch library"));
  bind_attribute_help(library_combo_, QStringLiteral("SwatchLibrarySelector"));
  connect(library_combo_, &QComboBox::activated, this, [this](int index) {
    jumpToLibrary(library_combo_->itemData(index).toString());
  });
  auto* library_row = new QHBoxLayout;
  library_row->setSpacing(4);
  library_row->addWidget(library_combo_, 1);
  // Solid | Gradient: one joined pair of text toggles filtering the libraries,
  // styled as a group by the theme (QWidget#SwatchKindFilter).
  auto* kinds = new QWidget(this);
  kinds->setObjectName(QStringLiteral("SwatchKindFilter"));
  auto* kinds_layout = new QHBoxLayout(kinds);
  kinds_layout->setContentsMargins(0, 0, 0, 0);
  kinds_layout->setSpacing(0);
  library_row->addWidget(kinds);
  const auto kind_button = [kinds, kinds_layout](const QString& text, const QString& id) {
    auto* button = new QToolButton(kinds);
    button->setObjectName(id);
    button->setText(text);
    button->setCheckable(true);
    button->setAccessibleName(text);
    bind_attribute_help(button, id);
    kinds_layout->addWidget(button);
    return button;
  };
  library_solid_ = kind_button(QStringLiteral("Solid"), QStringLiteral("SwatchKindSolid"));
  library_gradient_ = kind_button(QStringLiteral("Gradient"), QStringLiteral("SwatchKindGradient"));
  library_solid_->setChecked(options_.library_solid);
  library_gradient_->setChecked(options_.library_gradient);
  connect(library_solid_, &QToolButton::toggled, this, [this](bool on) {
    // Turning off the only shown kind switches to the other one.
    setLibraryKinds(on, on ? options_.library_gradient : true);
  });
  connect(library_gradient_, &QToolButton::toggled, this, [this](bool on) {
    setLibraryKinds(on ? options_.library_solid : true, on);
  });
  layout->addLayout(library_row);
  refreshLibraryCombo();

  scroll_ = make_scroll(QStringLiteral("SwatchScroll"), content_, sections_layout_);
  content_->setObjectName(QStringLiteral("SwatchSections"));
  layout->addWidget(scroll_, 1);
  // The selector follows scrolling, and a re-laid-out list (its range changes once
  // the new sections have their positions).
  connect(scroll_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { followLibraryScroll(); });
  connect(scroll_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { followLibraryScroll(); });

  rebuild_timer_.setSingleShot(true);
  rebuild_timer_.setInterval(100);
  connect(&rebuild_timer_, &QTimer::timeout, this, [this] { rebuild(); });
  qApp->installEventFilter(this);
}

void SwatchesPanel::loadOptions() {
  const QSettings settings;
  options_.list = settings.value(QStringLiteral("swatches/list"), false).toBool();
  options_.large = settings.value(QStringLiteral("swatches/large"), false).toBool();
  options_.show_recent = settings.value(QStringLiteral("swatches/showRecent"), true).toBool();
  options_.show_document = settings.value(QStringLiteral("swatches/showDocumentColors"), true).toBool();
  options_.library_solid = settings.value(QStringLiteral("swatches/librarySolid"), true).toBool();
  options_.library_gradient = settings.value(QStringLiteral("swatches/libraryGradient"), true).toBool();
  if (!options_.library_solid && !options_.library_gradient) options_.library_solid = options_.library_gradient = true;
  const int sort = settings.value(QStringLiteral("swatches/sort"), 0).toInt();
  options_.sort = sort >= 0 && sort <= 3 ? static_cast<core::SwatchSort>(sort) : core::SwatchSort::manual;
}

void SwatchesPanel::storeOptions() const {
  QSettings settings;
  settings.setValue(QStringLiteral("swatches/list"), options_.list);
  settings.setValue(QStringLiteral("swatches/large"), options_.large);
  settings.setValue(QStringLiteral("swatches/showRecent"), options_.show_recent);
  settings.setValue(QStringLiteral("swatches/showDocumentColors"), options_.show_document);
  settings.setValue(QStringLiteral("swatches/librarySolid"), options_.library_solid);
  settings.setValue(QStringLiteral("swatches/libraryGradient"), options_.library_gradient);
  settings.setValue(QStringLiteral("swatches/sort"), static_cast<int>(options_.sort));
}

void SwatchesPanel::buildMenu(QMenu& menu) {
  const auto option = [this](bool ViewOptions::* member, bool value) {
    options_.*member = value; storeOptions(); dirty_ = true; rebuild();
  };
  menu.addAction(QStringLiteral("New Swatch…"), this, [this] { newSwatch(); })
      ->setObjectName(QStringLiteral("SwatchNew"));
  menu.addAction(QStringLiteral("New Gradient Swatch"), this, [this] { newGradientSwatch(); })
      ->setObjectName(QStringLiteral("SwatchNewGradient"));
  menu.addAction(QStringLiteral("New Group"), this, [this] { newGroup(); })
      ->setObjectName(QStringLiteral("SwatchNewGroup"));
  menu.addAction(QStringLiteral("New Group from Image…"), this, [this] { newGroupFromImage(false); })
      ->setObjectName(QStringLiteral("SwatchNewGroupFromImage"));
  auto* from_selected = menu.addAction(QStringLiteral("New Group from Selected Image"), this,
                                       [this] { newGroupFromImage(true); });
  from_selected->setObjectName(QStringLiteral("SwatchNewGroupFromSelectedImage"));
  from_selected->setEnabled(selectionHasImage());
  auto* add = menu.addAction(QStringLiteral("Add Selected Colors"), this, [this] { addSelectedColors(); });
  add->setObjectName(QStringLiteral("SwatchAddSelected"));
  add->setEnabled(!editor_.session.selection().ordered.empty());
  menu.addSeparator();
  buildExchangeMenu(menu);  // SWATCH-003: Import/Export ASE, Paste Swatches, Libraries.
  menu.addSeparator();
  auto* view = menu.addMenu(QStringLiteral("View"));
  auto* views = new QActionGroup(view), *sizes = new QActionGroup(view);
  for (const auto& [label, list] : {std::pair{"Grid", false}, std::pair{"List", true}}) {
    auto* action = view->addAction(QString::fromLatin1(label), this, [option, list] {
      option(&ViewOptions::list, list);
    });
    action->setCheckable(true); action->setChecked(options_.list == list); views->addAction(action);
  }
  view->addSeparator();
  for (const auto& [label, large] : {std::pair{"Small", false}, std::pair{"Large", true}}) {
    auto* action = view->addAction(QString::fromLatin1(label), this, [option, large] {
      option(&ViewOptions::large, large);
    });
    action->setCheckable(true); action->setChecked(options_.large == large); sizes->addAction(action);
  }
  auto* sort = menu.addMenu(QStringLiteral("Sort"));
  auto* sorts = new QActionGroup(sort);
  for (const auto& [label, value] : {std::pair{"Manual", core::SwatchSort::manual},
                                     std::pair{"Hue", core::SwatchSort::hue},
                                     std::pair{"Luma", core::SwatchSort::luma},
                                     std::pair{"Hue then Luma", core::SwatchSort::hue_then_luma}}) {
    auto* action = sort->addAction(QString::fromLatin1(label), this, [this, value] {
      options_.sort = value; storeOptions(); dirty_ = true; rebuild();
    });
    action->setCheckable(true); action->setChecked(options_.sort == value); sorts->addAction(action);
  }
  auto* apply = menu.addAction(QStringLiteral("Apply Sort Order"), this, [this] {
    report(editor_.swatches.apply_swatch_sort_order(options_.sort));
  });
  apply->setEnabled(options_.sort != core::SwatchSort::manual);
  menu.addSeparator();
  auto* recent = menu.addAction(QStringLiteral("Show Recent"), this, [option](bool checked) {
    option(&ViewOptions::show_recent, checked);
  });
  recent->setCheckable(true); recent->setChecked(options_.show_recent);
  auto* document = menu.addAction(QStringLiteral("Show Document Colors"), this, [option](bool checked) {
    option(&ViewOptions::show_document, checked);
  });
  document->setCheckable(true); document->setChecked(options_.show_document);
}

void SwatchesPanel::refresh() {
  if (gradient_editor_) gradient_editor_->refresh();
  // A dock behind another tab stays shown for Qt. Only an empty visible region tells
  // that no part of the panel is on screen; collecting every document color after each
  // edit for it would be wasted work. watchDockTab() rebuilds when the tab returns.
  if (!isVisible() || visibleRegion().isEmpty()) {
    dirty_ = true;
    return;
  }
  if (!rebuild_timer_.isActive()) rebuild_timer_.start();
}

void SwatchesPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  watchDockTab();
  dirty_ = true;
  rebuild();
}

void SwatchesPanel::watchDockTab() {
  if (dock_tab_watched_) return;
  QDockWidget* dock = nullptr;
  for (auto* widget = parentWidget(); widget && !dock; widget = widget->parentWidget())
    dock = qobject_cast<QDockWidget*>(widget);
  if (!dock) return;
  dock_tab_watched_ = true;
  // The content of a tabbed dock receives no show event when its tab comes forward;
  // the dock's signal is the only report of it.
  connect(dock, &QDockWidget::visibilityChanged, this, [this](bool shown) {
    if (shown && dirty_) rebuild();
  });
}

bool SwatchesPanel::matchesFilter(const QString& name, core::Color color,
                                  const std::vector<core::GradientStop>& stops) const {
  auto text = search_->text().trimmed();
  if (text.isEmpty()) return true;
  if (name.contains(text, Qt::CaseInsensitive)) return true;
  // A color description matches by value; a gradient matches when any stop does.
  if (color_query_) {
    const bool described = stops.empty() ? color_query_matches(*color_query_, color)
        : std::ranges::any_of(stops, [this](const core::GradientStop& stop) {
            return color_query_matches(*color_query_, stop.color);
          });
    if (described) return true;
  }
  if (text.startsWith(QLatin1Char('#'))) text.remove(0, 1);
  return QString::fromStdString(core::color_hex(color)).contains(text, Qt::CaseInsensitive);
}

std::vector<SwatchesPanel::Section> SwatchesPanel::collectSections() const {
  const auto& document = editor_.session.document();
  const double frame = editor_.timeline.current_frame();
  const auto profile = output_color_profile(*this);
  const auto gamut = [&](core::Color color) {
    return profile && application::color_gamut_fit(color, *profile) != application::GamutFit::inside;
  };
  std::vector<Section> sections;
  if (options_.show_recent) {
    Section recent{Section::Kind::recent, {}, QStringLiteral("Recent"), {}};
    for (const auto& color : document.swatches.swatches().recent)
      if (matchesFilter({}, color))
        recent.chips.push_back({SwatchChip::Source::recent, {}, color,
            QString::fromStdString(core::color_hex(color)), core::SwatchType::plain, false, gamut(color)});
    sections.push_back(std::move(recent));
  }
  // Every document swatch in one Swatches grid, groups side by side; a group's name
  // (often the preset it came from) is in its chips' tooltips. Manual order keeps
  // ungrouped swatches first and then the groups in order; a sort orders them all.
  const auto sorted = core::sorted_swatch_ids(document, options_.sort);
  std::vector<core::Uuid> order;
  if (options_.sort == core::SwatchSort::manual) {
    std::unordered_map<core::Uuid, std::vector<core::Uuid>> grouped;
    for (const auto& id : sorted)
      if (const auto* swatch = document.swatches.find_swatch(id)) grouped[swatch->group].push_back(id);
    const auto append = [&](const core::Uuid& group) {
      if (const auto members = grouped.find(group); members != grouped.end())
        order.insert(order.end(), members->second.begin(), members->second.end());
    };
    append({});
    for (const auto& group : document.swatches.swatches().groups) append(group.id);
  } else {
    order = sorted;
  }
  std::unordered_map<core::Uuid, QString> group_names;
  for (const auto& group : document.swatches.swatches().groups)
    group_names[group.id] = QString::fromStdString(group.name);
  {
    Section section{Section::Kind::group, {}, QStringLiteral("Swatches"), {}};
    for (const auto& id : order) {
      const auto* swatch = document.swatches.find_swatch(id);
      if (!swatch) continue;
      // Gradient swatches show their stops at the current frame (SWATCH-002).
      auto stops = swatch->kind == core::SwatchKind::gradient
          ? core::sampled_gradient_swatch_stops(document, id, frame).value_or(swatch->stops)
          : std::vector<core::GradientStop>{};
      const auto color = stops.empty() ? core::sampled_swatch_color(document, id, frame).value_or(swatch->color)
                                       : stops.front().color;
      const auto name = swatch_display_name(*swatch);
      if (!matchesFilter(name, color, stops)) continue;
      const bool out = stops.empty() ? gamut(color) : std::ranges::any_of(stops, [&](const core::GradientStop& stop) {
        return gamut(stop.color);
      });
      section.chips.push_back({SwatchChip::Source::swatch, id, color, name, swatch->type,
          swatch_animated(document, id), out, std::ranges::find(selected_, id) != selected_.end(),
          0, std::move(stops)});  // Use counts are filled in one pass below.
      if (const auto name = group_names.find(swatch->group); name != group_names.end())
        section.chips.back().detail = name->second;
      section.chip_groups.push_back(swatch->group);
    }
    sections.push_back(std::move(section));
  }
  std::vector<core::Uuid> shown_swatches;
  for (const auto& section : sections)
    if (section.kind == Section::Kind::group)
      for (const auto& chip : section.chips) shown_swatches.push_back(chip.id);
  const auto uses = core::swatch_use_counts(document, shown_swatches);
  std::size_t use = 0;
  for (auto& section : sections)
    if (section.kind == Section::Kind::group)
      for (auto& chip : section.chips) chip.uses = uses[use++];
  if (options_.show_document) {
    Section colors{Section::Kind::document, {}, QStringLiteral("Document Colors"), {}};
    for (const auto& color : core::document_colors(document))
      if (matchesFilter({}, color))
        colors.chips.push_back({SwatchChip::Source::document, {}, color,
            QString::fromStdString(core::color_hex(color)), core::SwatchType::plain, false, gamut(color)});
    sections.push_back(std::move(colors));
  }
  appendLibrarySections(sections);  // SWATCH-003 user libraries and built-in presets.
  // Empty sections are hidden: Recent, Swatches and Document Colors appear once
  // they hold a color, and a search or the Solid | Gradient filter shows only the
  // sections with a match. Dropping a color on the panel still creates a swatch.
  std::erase_if(sections, [](const Section& section) { return section.chips.empty(); });
  return sections;
}

void SwatchesPanel::rebuild() {
  if (!isVisible()) { dirty_ = true; return; }
  // A hover preview owns an open transaction; rebuilding would retarget it.
  if (hovered_) { rebuild_timer_.start(); return; }
  std::erase_if(selected_, [this](const core::Uuid& id) { return !editor_.session.document().swatches.find_swatch(id); });
  refreshLibraryCombo();
  auto sections = collectSections();
  if (!dirty_ && sections == shown_) return;
  dirty_ = false;
  const bool same_shape = sections.size() == shown_.size() && grids_.size() == shown_.size() &&
      std::ranges::equal(sections, shown_, [](const Section& a, const Section& b) {
        return a.kind == b.kind && a.group == b.group && a.title == b.title && a.chips.size() == b.chips.size();
      });
  shown_ = std::move(sections);
  if (!same_shape) { populate(shown_); return; }
  for (std::size_t i = 0; i < shown_.size(); ++i)
    if (grids_[i]) grids_[i]->setChips(shown_[i].chips, options_.list, options_.large);
  fitPinnedArea();
}

void SwatchesPanel::setLibraryKinds(bool solid, bool gradient) {
  options_.library_solid = solid;
  options_.library_gradient = gradient;
  for (auto [button, on] : {std::pair{library_solid_, solid}, std::pair{library_gradient_, gradient}}) {
    const QSignalBlocker blocker(button);
    button->setChecked(on);
  }
  storeOptions();
  dirty_ = true;
  rebuild();
}

void SwatchesPanel::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  fitPinnedArea();
}

void SwatchesPanel::fitPinnedArea() {
  if (!pinned_scroll_ || !pinned_layout_) return;
  const int width = pinned_scroll_->viewport()->width();
  const int content = pinned_layout_->totalHeightForWidth(std::max(1, width));
  // Up to 45 % of the panel: the libraries below always keep room to scroll.
  const int limit = std::max(60, height() * 45 / 100);
  const int fitted = std::min(content, limit);
  if (pinned_scroll_->height() != fitted) pinned_scroll_->setFixedHeight(fitted);
}

void SwatchesPanel::populate(const std::vector<Section>& sections) {
  for (auto* layout : {pinned_layout_, sections_layout_})
    while (auto* item = layout->takeAt(0)) {
      if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
      delete item;
    }
  grids_.clear();
  for (std::size_t i = 0; i < sections.size(); ++i) {
    const auto& section = sections[i];
    const bool ungrouped = section.kind == Section::Kind::group && section.group.empty();
    // Libraries scroll in the lower area; the document's own colors stay pinned.
    const bool library = section.kind == Section::Kind::library;
    auto* layout = library ? sections_layout_ : pinned_layout_;
    auto* parent = library ? content_ : pinned_content_;
    auto* header = sectionHeader(section, parent);
    layout->addWidget(header);
    // Shown now, not on the layout's queued show, so the pinned area can be fitted at once.
    header->show();
    SwatchChipGrid* grid{};
    grid = new SwatchChipGrid({
        .hovered = [this, i](int index) {
          const auto* chip = index >= 0 && i < shown_.size() && index < static_cast<int>(shown_[i].chips.size())
              ? &shown_[i].chips[static_cast<std::size_t>(index)] : nullptr;
          if (chip && shown_[i].kind == Section::Kind::library) {
            // Library chips preview their color as a copy; gradients preview as used.
            if (!chip->stops.empty()) { previewLibraryChip(shown_[i], index); return; }
            SwatchChip copy{SwatchChip::Source::recent, {}, chip->color, chip->name, core::SwatchType::plain};
            previewChip(&copy);
            return;
          }
          previewChip(chip);
        },
        .clicked = [this, i](int index, Qt::KeyboardModifiers modifiers) {
          if (i >= shown_.size()) return;
          if (shown_[i].kind == Section::Kind::library) libraryChipClicked(shown_[i], index, modifiers);
          else chipClicked(shown_[i], index, modifiers);
        },
        .activated = [this, i](int index) {
          if (i >= shown_.size() || index >= static_cast<int>(shown_[i].chips.size())) return;
          if (shown_[i].kind == Section::Kind::library) return;
          const auto& chip = shown_[i].chips[static_cast<std::size_t>(index)];
          if (chip.source != SwatchChip::Source::swatch) return;
          auto ids = std::ranges::find(selected_, chip.id) != selected_.end() ? selected_
                                                                              : std::vector{chip.id};
          editSwatches(std::move(ids), grids_[i]);
        },
        .context = [this, i](int index, QPoint global) {
          if (i >= shown_.size()) return;
          if (shown_[i].kind == Section::Kind::library) libraryChipContext(shown_[i], index, global);
          else chipContext(shown_[i], index, global, grids_[i]);
        },
        .dropped = [this, i](const core::Uuid& swatch, int index, bool replace) {
          if (i < shown_.size()) chipDropped(shown_[i], swatch, index, replace);
        }}, section.kind == Section::Kind::group, parent);
    grid->setObjectName(section.kind == Section::Kind::recent ? QStringLiteral("SwatchRecentGrid")
        : section.kind == Section::Kind::document ? QStringLiteral("SwatchDocumentColorsGrid")
        : section.kind == Section::Kind::library ? QStringLiteral("SwatchLibraryGrid_") + section.title
        : ungrouped ? QStringLiteral("SwatchGrid")
                    : QStringLiteral("SwatchGroupGrid_") + QString::fromStdString(section.group.text()));
    grid->setAccessibleName(section.title.isEmpty() ? QStringLiteral("Swatches") : section.title);
    grid->setFlush(true);
    grid->setChips(section.chips, options_.list, options_.large);
    layout->addWidget(grid);
    grid->show();
    grids_.emplace_back(grid);
  }
  sections_layout_->addStretch(1);
  fitPinnedArea();
  followLibraryScroll();
}

// A section is just its name: no dividers and no collapsing, every color stays
// one glance away.
QWidget* SwatchesPanel::sectionHeader(const Section& section, QWidget* parent) {
  auto* header = new QWidget(parent);
  header->setObjectName(section.kind == Section::Kind::recent ? QStringLiteral("SwatchRecentHeader")
      : section.kind == Section::Kind::document ? QStringLiteral("SwatchDocumentColorsHeader")
      : section.kind == Section::Kind::library ? QStringLiteral("SwatchLibraryHeader")
                                                 : QStringLiteral("SwatchGroupHeader"));
  header->setProperty("swatchLibrary", section.library);
  header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto* column = new QVBoxLayout(header);
  column->setContentsMargins(2, 4, 2, 1);
  column->setSpacing(3);
  auto* label = new QLabel(section.title, header);
  label->setObjectName(QStringLiteral("SwatchSectionLabel"));
  label->setStyleSheet(QStringLiteral("QLabel#SwatchSectionLabel{color:#9A9D95;background:transparent;}"));
  column->addWidget(label);
  header->setAccessibleName(section.title);
  return header;
}

}  // namespace vecto::ui::windows
