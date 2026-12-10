#include "pixel_art_menu.hpp"

#include "../windows/attribute_tooltips.hpp"
#include "../windows/product_dialog.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtGui/QActionGroup>
#include <QtWidgets/QMenu>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace vecto_desktop {
namespace {
using vecto::core::ActionResult;
using vecto::core::EditorServices;
using vecto::core::PixelSnap;
using vecto::core::RasterExportPreset;
using vecto::ui::windows::attribute_action_tooltip;

constexpr std::array<std::uint32_t, 6> kUpscales{1, 2, 3, 4, 8, 16};

const vecto::core::ArtboardIntent* active_board(EditorServices& editor) {
  if (!editor.session.document_open()) return nullptr;
  return editor.session.document().find_artboard(editor.session.active_artboard_id());
}

// The artboard's own values are its active render setting's values.
ActionResult edit_active_setting(EditorServices& editor, const std::function<void(RasterExportPreset&)>& change) {
  const auto* board = active_board(editor);
  if (!board) return {false, "Select an artboard first"};
  auto draft = *board;
  change(draft.output_preset);
  draft.output_preset = vecto::core::canonical_output_preset(draft.output_preset);
  return editor.artboards.apply_render_settings(draft);
}

QAction* add_action(QMenu& menu, const QString& text, const QString& id, const QString& help = {}) {
  auto* action = menu.addAction(text);
  action->setObjectName(id);
  action->setToolTip(attribute_action_tooltip(help.isEmpty() ? id : help));
  return action;
}
}  // namespace

void add_pixel_art_menu(QMenu& render, QWidget& window, EditorServices& editor,
                        std::function<void(const ActionResult&)> applied) {
  auto* menu = render.addMenu(QStringLiteral("Pixel Art"));
  menu->setObjectName(QStringLiteral("PixelArtMenu"));
  menu->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("PixelArtMenu")));
  menu->setToolTipsVisible(true);

  auto* unavailable = add_action(*menu, QStringLiteral("Raster formats only (SVG and PDF stay vector)"),
                                 QStringLiteral("PixelArtVectorFormat"), QStringLiteral("OutputPixelArtVectorFormat"));
  unavailable->setEnabled(false);

  auto* snap_menu = menu->addMenu(QStringLiteral("Pixel Snap"));
  snap_menu->setObjectName(QStringLiteral("PixelArtSnapMenu"));
  snap_menu->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("OutputPixelSnap")));
  snap_menu->setToolTipsVisible(true);
  auto* snaps = new QActionGroup(snap_menu);
  const std::array<std::pair<PixelSnap, const char*>, 3> snap_choices{{
      {PixelSnap::off, "Off"}, {PixelSnap::groups, "Groups"}, {PixelSnap::objects, "Objects"}}};
  for (const auto& [value, label] : snap_choices) {
    auto* action = add_action(*snap_menu, QString::fromLatin1(label),
                              QStringLiteral("PixelArtSnap") + QString::fromLatin1(label));
    action->setCheckable(true);
    action->setActionGroup(snaps);
    QObject::connect(action, &QAction::triggered, menu, [&editor, applied, value] {
      applied(edit_active_setting(editor, [value](RasterExportPreset& preset) { preset.pixel_snap = value; }));
    });
  }

  auto* antialiasing = add_action(*menu, QStringLiteral("Anti-aliasing"), QStringLiteral("PixelArtAntialiasing"));
  antialiasing->setCheckable(true);
  QObject::connect(antialiasing, &QAction::triggered, menu, [&editor, applied](bool checked) {
    applied(edit_active_setting(editor, [checked](RasterExportPreset& preset) { preset.antialiasing = checked; }));
  });

  auto* upscale_menu = menu->addMenu(QStringLiteral("Upscale"));
  upscale_menu->setObjectName(QStringLiteral("PixelArtUpscaleMenu"));
  upscale_menu->menuAction()->setToolTip(attribute_action_tooltip(QStringLiteral("OutputUpscale")));
  upscale_menu->setToolTipsVisible(true);
  auto* upscales = new QActionGroup(upscale_menu);
  for (const auto factor : kUpscales) {
    auto* action = add_action(*upscale_menu, QStringLiteral("%1×").arg(factor),
                              QStringLiteral("PixelArtUpscale%1").arg(factor));
    action->setCheckable(true);
    action->setActionGroup(upscales);
    QObject::connect(action, &QAction::triggered, menu, [&editor, applied, factor] {
      applied(edit_active_setting(editor, [factor](RasterExportPreset& preset) { preset.upscale = factor; }));
    });
  }
  auto* custom = add_action(*upscale_menu, QStringLiteral("Custom…"), QStringLiteral("PixelArtUpscaleCustom"));
  custom->setCheckable(true);
  custom->setActionGroup(upscales);
  QObject::connect(custom, &QAction::triggered, menu, [&editor, &window, applied] {
    const auto* board = active_board(editor);
    if (!board) return;
    const auto factor = vecto::ui::windows::prompt_integer(&window, QStringLiteral("Upscale"),
        QStringLiteral("Whole-pixel enlargement of the finished frame"), static_cast<int>(board->output_preset.upscale),
        1, static_cast<int>(vecto::core::kMaximumOutputUpscale));
    if (!factor) return;
    applied(edit_active_setting(editor, [factor](RasterExportPreset& preset) {
      preset.upscale = static_cast<std::uint32_t>(*factor);
    }));
  });

  QObject::connect(menu, &QMenu::aboutToShow, menu,
                   [&editor, unavailable, snap_menu, snaps, antialiasing, upscale_menu, upscales, custom] {
    const auto* board = active_board(editor);
    const bool idle = board && !editor.session.transaction_active() && !editor.session.text_edit().has_value();
    const bool raster = board && vecto::core::raster_pixel_output(board->output_preset.format);
    unavailable->setVisible(board && !raster);
    for (QAction* action : {snap_menu->menuAction(), antialiasing, upscale_menu->menuAction()})
      action->setEnabled(idle && raster);
    if (!board) return;
    const auto& preset = board->output_preset;
    snaps->actions()[static_cast<qsizetype>(preset.pixel_snap)]->setChecked(true);
    antialiasing->setChecked(preset.antialiasing);
    const auto preset_row = std::ranges::find(kUpscales, preset.upscale);
    if (preset_row != kUpscales.end()) {
      upscales->actions()[preset_row - kUpscales.begin()]->setChecked(true);
      custom->setText(QStringLiteral("Custom…"));
    } else {
      custom->setChecked(true);
      custom->setText(QStringLiteral("Custom (%1×)…").arg(preset.upscale));
    }
  });
}
}  // namespace vecto_desktop
