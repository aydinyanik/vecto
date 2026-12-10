#include "particle3d_desktop_stress.hpp"
#include "splat_desktop_stress.hpp"
// Harness-only command-line handling for vecto-desktop-harness: smoke, stress,
// demo and diagnostic modes. The Vecto application never compiles this file.
#include "desktop_harness_entry.hpp"
#include "automation_lifecycle_smoke.hpp"
#include "settings_window.hpp"
#include "ui_theme.hpp"
#include "node_graph_card_visual.hpp"
#include "node_graph_preferences.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtGui/QScreen>
#ifdef _WIN32
#include <QtGui/private/qguiapplication_p.h>
#endif

namespace vecto_desktop {

namespace {
void interface_theme_smoke(QApplication& application, VectoWindow& window) {
  using namespace vecto::ui::windows;
  SettingsWindow settings(&window);
  settings.show();
  application.processEvents();
  auto* theme = settings.findChild<QComboBox*>(QStringLiteral("InterfaceTheme"));
  auto* apply = settings.findChild<QPushButton*>(QStringLiteral("ApplyTheme"));
  if (!theme || !apply) { application.exit(2); return; }
  for (const auto selected : {UiTheme::Light, UiTheme::Midnight, UiTheme::Ocean,
                              UiTheme::Orchid, UiTheme::Sky, UiTheme::Slate,
                              UiTheme::NeutralDark,
                              UiTheme::LatteAmber, UiTheme::Dark}) {
    theme->setCurrentIndex(theme->findData(static_cast<int>(selected)));
    std::fprintf(stdout, "Applying desktop theme %d.\n", static_cast<int>(selected));
    std::fflush(stdout);
    QElapsedTimer elapsed;
    elapsed.start();
    apply->click();
    application.processEvents();
    const auto milliseconds = elapsed.elapsed();
    std::fprintf(stdout, "Desktop theme %d applied in %lld ms (%lld widgets).\n",
        static_cast<int>(selected), static_cast<long long>(milliseconds),
        static_cast<long long>(QApplication::allWidgets().size()));
    std::fflush(stdout);
    if (ui_theme() != selected || apply->isEnabled() || milliseconds > 2500) {
      std::fprintf(stderr, "Theme Apply must complete and return to the desktop event loop within 2.5 s.\n");
      application.exit(2);
      return;
    }
    const auto capture_path = qEnvironmentVariable("VECTO_THEME_CAPTURE");
    if (!capture_path.isEmpty()) {
      settings.hide();
      // Let the native compositor finish unmapping the dialog before capturing
      // the Skia child window and its surrounding desktop chrome.
      QEventLoop settled;
      QTimer::singleShot(250, &settled, &QEventLoop::quit);
      settled.exec();
      QDir{}.mkpath(capture_path);
      const auto image = window.screen()->grabWindow(window.winId());
      if (!image.save(capture_path + QStringLiteral("/theme-%1.png").arg(static_cast<int>(selected)))) {
        std::fprintf(stderr, "Cannot capture themed desktop.\n");
        application.exit(2);
        return;
      }
      settings.show();
      application.processEvents();
    }
  }
  application.exit(0);
}
}  // namespace

int harness_reject_unsupported(QApplication& application) {
#ifndef _WIN32
  for (const auto& argument : application.arguments()) {
    if (argument == QStringLiteral("--interface-theme-smoke") ||
         argument == QStringLiteral("--automation-lifecycle-smoke") ||
         argument == QStringLiteral("--linux-smoke") ||
         argument == QStringLiteral("--hierarchy-navigation-smoke") ||
         argument == QStringLiteral("--object-manager-navigation-smoke") ||
         argument == QStringLiteral("--perspective-grid-smoke") ||
          argument == QStringLiteral("--editing-history-smoke") ||
          argument == QStringLiteral("--canvas-context-menu-smoke") ||
          argument == QStringLiteral("--status-notice-smoke") ||
         argument == QStringLiteral("--knife-smoke") ||
         argument == QStringLiteral("--material-graph-typing-smoke") ||
         argument == QStringLiteral("--gradient-animation-smoke") ||
          argument == QStringLiteral("--grid-warp-animation-smoke") ||
            argument == QStringLiteral("--canvas-bend-animation-smoke") ||
            argument == QStringLiteral("--canvas-parameter-animation-smoke") ||
            argument == QStringLiteral("--artistic-text-animation-smoke") ||
             argument == QStringLiteral("--area-text-animation-smoke") ||
             argument == QStringLiteral("--curve-shape-animation-smoke") ||
             argument == QStringLiteral("--timeline-key-tools-smoke") ||
        argument == QStringLiteral("--maze-smoke") ||
        argument == QStringLiteral("--projected-shadow-smoke") ||
        argument == QStringLiteral("--recursive-repeat-smoke") ||
        argument == QStringLiteral("--physics-connection-smoke") ||
        argument == QStringLiteral("--layout-smoke") ||
        argument == QStringLiteral("--pixel-selection-smoke") ||
        argument == QStringLiteral("--halftone-stress") ||
        argument == QStringLiteral("--playback-cache-stress") ||
        argument == QStringLiteral("--node-graph-stress") ||
        argument == QStringLiteral("--particle-stress") ||
        argument == QStringLiteral("--particle3d-stress") ||
        argument == QStringLiteral("--splat-stress") ||
        argument == QStringLiteral("--motion-profile-handles-smoke") ||
        argument == QStringLiteral("--motion-path-stress") ||
        argument == QStringLiteral("--motion-path-stress-batches")) continue;
    if (argument.startsWith(QStringLiteral("--")) &&
        (argument.contains(QStringLiteral("-smoke")) || argument == QStringLiteral("--smoke") ||
         argument.contains(QStringLiteral("-stress")))) {
      std::fprintf(stderr, "This native Windows evidence command is not available on Linux.\n");
      return 2;
    }
  }
#else
  (void)application;
#endif
  return 0;
}

bool harness_isolate_settings(QApplication& application, std::unique_ptr<QTemporaryDir>& recent_test_settings) {
#ifdef _WIN32
  if (qEnvironmentVariableIsSet("VECTO_TEST_SETTINGS_HOME")) {
    // Under ctest (see tests/support/test_settings_isolation.cpp): no popup/tooltip roll-in
    // effects, which Linux does not have, and activation despite the foreground lock.
    QApplication::setEffectEnabled(Qt::UI_General, false);
    using WindowsApplication = QNativeInterface::Private::QWindowsApplication;
    if (auto* windows = application.nativeInterface<WindowsApplication>())
      windows->setWindowActivationBehavior(WindowsApplication::AlwaysActivateWindow);
  }
#endif
  const bool recent_test = application.arguments().contains(QStringLiteral("--recent-files-smoke"));
  const bool lifecycle_test = application.arguments().contains(QStringLiteral("--automation-lifecycle-smoke"));
  // These change persisted interface/canvas preferences.
  const bool theme_test = application.arguments().contains(QStringLiteral("--interface-theme-smoke")) ||
                          application.arguments().contains(QStringLiteral("--object-manager-navigation-smoke")) ||
                          application.arguments().contains(QStringLiteral("--editing-history-smoke")) ||
                          application.arguments().contains(QStringLiteral("--canvas-context-menu-smoke"));
  if (recent_test || theme_test || lifecycle_test) {
    recent_test_settings = std::make_unique<QTemporaryDir>();
    if (!recent_test_settings->isValid()) return false;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, recent_test_settings->path());
    if (theme_test || lifecycle_test)
      QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, recent_test_settings->path());
    application.setOrganizationName(lifecycle_test ? QStringLiteral("VectoAutomationLifecycleTest") :
        theme_test ? QStringLiteral("VectoThemeTest") : QStringLiteral("VectoRecentFilesTest"));
  }
  return true;
}

bool harness_smoke_window(QApplication& application) {
  const bool smoke = application.arguments().contains(QStringLiteral("--interface-theme-smoke")) ||
      application.arguments().contains(QStringLiteral("--object-manager-navigation-smoke")) ||
      application.arguments().contains(QStringLiteral("--smoke")) ||
      application.arguments().contains(QStringLiteral("--slice001-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice002-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice003-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice004-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice005-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice006-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice010-smoke")) ||
      application.arguments().contains(QStringLiteral("--slice011-smoke")) ||
      application.arguments().contains(QStringLiteral("--artistic-text-smoke")) ||
      application.arguments().contains(QStringLiteral("--attribute-tabs-smoke")) ||
      application.arguments().contains(QStringLiteral("--knife-smoke"));
  const bool primitive_smoke =
      application.arguments().contains(QStringLiteral("--primitive001-smoke"));
  const bool keep_open = application.arguments().contains(QStringLiteral("--keep-open"));
  return (smoke || primitive_smoke ||
          application.arguments().contains(QStringLiteral("--hierarchy-navigation-smoke"))) && !keep_open;
}

int harness_schedule(QApplication& application, DesktopHarnessWindow& window) {
  const auto lifecycle = application.arguments().indexOf(QStringLiteral("--automation-lifecycle-smoke"));
  if (lifecycle >= 0) {
    if (lifecycle + 1 >= application.arguments().size() || application.arguments()[lifecycle + 1].startsWith("--")) {
      std::fprintf(stderr, "--automation-lifecycle-smoke requires an evidence directory.\n");
      return 2;
    }
    QTimer::singleShot(0, &window, [&window, directory = application.arguments()[lifecycle + 1]] {
      AutomationLifecycleSmoke::start(window, directory);
    });
  }
  if (application.arguments().contains(QStringLiteral("--interface-theme-smoke")))
    QTimer::singleShot(500, &window, [&application, &window] { interface_theme_smoke(application, window); });
#ifdef _WIN32
  const bool recent_test = application.arguments().contains(QStringLiteral("--recent-files-smoke"));
#endif
  if (application.arguments().contains(QStringLiteral("--maze-smoke")))
    QTimer::singleShot(500, &window, [&window] {
      QApplication::exit(window.exercise_maze_endpoint_contract() ? 0 : 1);
    });
  if (const auto tree = application.arguments().indexOf(QStringLiteral("--widget-tree")); tree >= 0) {
    if (tree + 1 >= application.arguments().size()) {
      std::fprintf(stderr, "--widget-tree requires an output path.\n");
      return 2;
    }
    QTimer::singleShot(1500, &window, [&window, file = application.arguments()[tree + 1]] {
      QApplication::exit(harness_write_widget_tree(window, file) ? 0 : 1);
    });
  }
  if (application.arguments().contains(QStringLiteral("--projected-shadow-smoke")))
    QTimer::singleShot(500, &window, [&window] {
      QApplication::exit(window.run_projected_shadow_ui_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--recursive-repeat-smoke")))
    QTimer::singleShot(500, &window, [&window] {
      QApplication::exit(window.run_recursive_repeat_ui_smoke() ? 0 : 1);
    });
#ifndef _WIN32
  const auto linux_smoke = application.arguments().contains(QStringLiteral("--linux-smoke"));
  const auto ready_argument = application.arguments().indexOf(QStringLiteral("--linux-ready-file"));
  const auto capture_argument = application.arguments().indexOf(QStringLiteral("--linux-capture"));
  if ((ready_argument >= 0 && (ready_argument + 1 >= application.arguments().size() ||
          application.arguments()[ready_argument + 1].startsWith(QStringLiteral("--")))) ||
      (capture_argument >= 0 && (capture_argument + 1 >= application.arguments().size() ||
          application.arguments()[capture_argument + 1].startsWith(QStringLiteral("--"))))) {
    std::fprintf(stderr, "Linux readiness/capture options require an output path.\n");
    return 2;
  }
  if (linux_smoke || ready_argument >= 0) {
    const auto ready = ready_argument >= 0 ? application.arguments()[ready_argument + 1] : QString{};
    const auto capture = capture_argument >= 0 ? application.arguments()[capture_argument + 1] : QString{};
    QTimer::singleShot(0, &window, [&window, linux_smoke, ready, capture] {
      std::function<bool()> smoke_check;
      if (linux_smoke) smoke_check = [&window] { return window.run_primitive_creation_smoke(); };
      window.begin_linux_validation(linux_smoke, ready, capture, std::move(smoke_check));
    });
  }
#endif
  const auto motion_stress = application.arguments().indexOf(QStringLiteral("--motion-path-stress"));
  const auto playback_stress = application.arguments().indexOf(QStringLiteral("--playback-cache-stress"));
  const auto graph_stress = application.arguments().indexOf(QStringLiteral("--node-graph-stress"));
  const auto particle_stress = application.arguments().indexOf(QStringLiteral("--particle-stress"));
  const auto particle3d_stress = application.arguments().indexOf(QStringLiteral("--particle3d-stress"));
  if (particle3d_stress >= 0) {
    if (particle3d_stress + 1 >= application.arguments().size() || application.arguments()[particle3d_stress + 1].startsWith("--")) {
      std::fprintf(stderr, "--particle3d-stress requires an output directory.\n"); return 2;
    }
    const auto output = application.arguments()[particle3d_stress + 1];
    QTimer::singleShot(500, &window, [output] { run_particle3d_stress(output); });
  }
  const auto splat_stress = application.arguments().indexOf(QStringLiteral("--splat-stress"));
  if (splat_stress >= 0) {
    if (splat_stress + 1 >= application.arguments().size() || application.arguments()[splat_stress + 1].startsWith("--")) {
      std::fprintf(stderr, "--splat-stress requires an output directory.\n");
      return 2;
    }
    const auto output = application.arguments()[splat_stress + 1];
    QTimer::singleShot(500, &window, [output] { run_splat_stress(output); });
  }

  if (particle_stress >= 0) {
    if (particle_stress + 1 >= application.arguments().size() || application.arguments()[particle_stress + 1].startsWith("--")) {
      std::fprintf(stderr, "--particle-stress requires an output directory.\n"); return 2;
    }
    const auto output = application.arguments()[particle_stress + 1];
    QTimer::singleShot(500, &window, [&window, output] { window.run_particle_stress(output); });
  }
  if (graph_stress >= 0) {
    if (graph_stress + 1 >= application.arguments().size() || application.arguments()[graph_stress + 1].startsWith("--")) {
      std::fprintf(stderr, "--node-graph-stress requires an output directory.\n"); return 2;
    }
    const auto output = application.arguments()[graph_stress + 1];
    const bool cards_visual = application.arguments().contains(QStringLiteral("--node-graph-card-visual"));
    // Both harnesses measure and capture cards with their setting rows painted.
    vecto::ui::windows::node_graph_preferences().use_settings_display(vecto::ui::windows::NodeSettingsDisplay::on_nodes);
    QTimer::singleShot(500, &window, [&window, output, cards_visual] {
      if (cards_visual) run_node_graph_card_visual(window, output);
      else window.run_node_graph_stress(output);
    });
  }
  if (playback_stress >= 0) {
    if (playback_stress + 1 >= application.arguments().size() || application.arguments()[playback_stress + 1].startsWith("--")) {
      std::fprintf(stderr, "--playback-cache-stress requires an output directory.\n"); return 2;
    }
    const auto output = application.arguments()[playback_stress + 1];
    QTimer::singleShot(500, &window, [&window, output] { window.run_playback_cache_stress(output); });
  }
  const auto halftone_stress = application.arguments().indexOf(QStringLiteral("--halftone-stress"));
  if (halftone_stress >= 0) {
    if (halftone_stress+1 >= application.arguments().size() ||
        application.arguments()[halftone_stress+1].startsWith(QStringLiteral("--"))) {
      std::fprintf(stderr,"--halftone-stress requires an output directory.\n"); return 2;
    }
    const auto output=application.arguments()[halftone_stress+1];
    QTimer::singleShot(500,&window,[&window,output] { window.run_halftone_stress(output); });
  }
  if (motion_stress >= 0) {
    if (motion_stress + 1 >= application.arguments().size() ||
        application.arguments()[motion_stress + 1].startsWith(QStringLiteral("--"))) {
      std::fprintf(stderr, "--motion-path-stress requires an output directory.\n");
      return 2;
    }
    const auto output = application.arguments()[motion_stress + 1];
    QTimer::singleShot(500, &window, [&window, output] { window.run_motion_path_stress(output); });
  }
  if (application.arguments().contains(QStringLiteral("--editing-history-smoke")))
    QTimer::singleShot(400, &window, [&window] { window.run_editing_history_smoke(); });
  if (application.arguments().contains(QStringLiteral("--canvas-context-menu-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_canvas_context_menu_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--status-notice-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_status_notice_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--object-manager-navigation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_object_manager_navigation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--gradient-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_gradient_toolbar_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--grid-warp-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_grid_warp_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--canvas-bend-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_canvas_bend_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--canvas-parameter-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_canvas_parameter_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--artistic-text-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_artistic_text_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--area-text-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_area_text_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--curve-shape-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_curve_shape_animation_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--timeline-key-tools-smoke")))
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.run_timeline_key_tools_smoke() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--knife-smoke")))
    QTimer::singleShot(400, &window, [&window] { QApplication::exit(window.run_knife_smoke() ? 0 : 1); });
  if (application.arguments().contains(QStringLiteral("--material-graph-typing-smoke")))
    QTimer::singleShot(400, &window, [&window] { QApplication::exit(window.run_material_graph_typing_smoke() ? 0 : 1); });
  const auto navigation_smoke = application.arguments().indexOf(QStringLiteral("--hierarchy-navigation-smoke"));
  if (navigation_smoke >= 0 && navigation_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[navigation_smoke + 1];
    QTimer::singleShot(400, &window, [&window, output] { window.run_hierarchy_navigation_smoke(output); });
  }
  const auto motion_handles_smoke = application.arguments().indexOf(QStringLiteral("--motion-profile-handles-smoke"));
  if (motion_handles_smoke >= 0 && motion_handles_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[motion_handles_smoke+1];
    QTimer::singleShot(200,&window,[&window,output] { window.run_motion_profile_handles_smoke(output); });
  }
#ifdef _WIN32
  if (recent_test)
    QTimer::singleShot(400, &window, [&window] {
      QApplication::exit(window.exercise_recent_files() ? 0 : 1);
    });
  if (application.arguments().contains(QStringLiteral("--hierarchy-animation-smoke")))
    QTimer::singleShot(400, &window, [&window] { window.run_hierarchy_animation_smoke(); });
  if (application.arguments().contains(QStringLiteral("--filter-layer-smoke")))
    QTimer::singleShot(500, &window, [&window] { window.run_filter_layer_smoke(); });
  const auto material_smoke = application.arguments().indexOf(QStringLiteral("--material-fx-smoke"));
  const auto rgb_curves_smoke = application.arguments().indexOf(QStringLiteral("--rgb-curves-smoke"));
  if (rgb_curves_smoke >= 0) {
    if (rgb_curves_smoke + 1 >= application.arguments().size() ||
        application.arguments()[rgb_curves_smoke + 1].startsWith(QStringLiteral("--"))) {
      std::fprintf(stderr, "Usage: Vecto --rgb-curves-smoke outputdir\n");
      return 2;
    }
    const auto output = application.arguments()[rgb_curves_smoke + 1];
    QTimer::singleShot(400, &window, [&window, output] { window.run_rgb_curves_smoke(output); });
  }
  if (material_smoke >= 0 && material_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[material_smoke+1];
    QTimer::singleShot(400,&window,[&window,output] { window.run_material_fx_smoke(output); });
  }
  const auto dock_smoke = application.arguments().indexOf(QStringLiteral("--dock-header-smoke"));
  if (dock_smoke >= 0 && dock_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[dock_smoke + 1];
    QTimer::singleShot(400, &window, [&window, output] { window.run_dock_header_smoke(output); });
  }
  const auto color_smoke = application.arguments().indexOf(QStringLiteral("--color-animation-smoke"));
  if (color_smoke >= 0 && color_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[color_smoke+1];
    QTimer::singleShot(400,&window,[&window,output] { window.run_color_animation_smoke(output); });
  }
  const auto property_flyout_smoke = application.arguments().indexOf(QStringLiteral("--property-flyout-smoke"));
  if (property_flyout_smoke >= 0 && property_flyout_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[property_flyout_smoke + 1];
    QTimer::singleShot(400, &window, [&window, output] { window.run_property_flyout_smoke(output); });
  }
  if (application.arguments().contains(QStringLiteral("--nested-source-editing-smoke")))
    QTimer::singleShot(400, &window, [&window] { window.run_nested_source_editing_smoke(); });
  if (application.arguments().contains(QStringLiteral("--canvas-resize-modes-smoke")))
    QTimer::singleShot(400, &window, [&window] { window.run_canvas_resize_modes_smoke(); });
  if (application.arguments().contains(QStringLiteral("--handle-symbol-smoke")))
    QTimer::singleShot(400, &window, [&window] { window.run_handle_symbols_smoke(); });
  const auto point_generator_smoke=application.arguments().indexOf(QStringLiteral("--point-generator-smoke"));
  if(point_generator_smoke>=0 && point_generator_smoke+1<application.arguments().size()) {
    const auto output=application.arguments()[point_generator_smoke+1];
    QTimer::singleShot(250,&window,[&window,output]{window.run_point_generator_smoke(output);});
  }
  const auto point_tag_smoke = application.arguments().indexOf(QStringLiteral("--point-selection-tag-smoke"));
  if (point_tag_smoke >= 0 && point_tag_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[point_tag_smoke + 1];
    QTimer::singleShot(400, &window, [&window, output] { window.run_point_selection_tag_smoke(output); });
  }
  const auto tag_smoke = application.arguments().indexOf(QStringLiteral("--object-manager-tags-smoke"));
  if (tag_smoke >= 0) {
    const auto output = tag_smoke + 1 < application.arguments().size()
        ? application.arguments()[tag_smoke + 1] : QString{};
    QTimer::singleShot(200, &window, [&window, output] { window.run_object_manager_tag_test(output); });
  }
  const auto animation_smoke = application.arguments().indexOf(QStringLiteral("--animation-curves-smoke"));
  if (animation_smoke >= 0 && animation_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[animation_smoke + 1];
    QTimer::singleShot(200, &window, [&window, output] { window.run_animation_curve_smoke(output); });
  }
  const auto motor_smoke=application.arguments().indexOf(QStringLiteral("--physics-motor-smoke"));
  const auto force_smoke=application.arguments().indexOf(QStringLiteral("--physics-force-smoke"));
  if(force_smoke>=0&&force_smoke+1<application.arguments().size()) {
    const auto output=application.arguments()[force_smoke+1];
    QTimer::singleShot(500,&window,[&window,output]{window.run_physics_force_smoke(output);});
  }
  if(motor_smoke>=0&&motor_smoke+1<application.arguments().size()) {
    const auto output=application.arguments()[motor_smoke+1];
    QTimer::singleShot(500,&window,[&window,output]{window.run_physics_motor_smoke(output);});
  }
  const auto guide_smoke=application.arguments().indexOf(QStringLiteral("--physics-guide-smoke"));
  if(guide_smoke>=0&&guide_smoke+1<application.arguments().size()) {
    const auto output=application.arguments()[guide_smoke+1];
    QTimer::singleShot(500,&window,[&window,output]{window.run_physics_guide_smoke(output);});
  }
#endif
  const auto physics_demo = application.arguments().indexOf(QStringLiteral("--physics-demo"));
  const auto layout_smoke = application.arguments().indexOf(QStringLiteral("--layout-smoke"));
  if (layout_smoke >= 0 && layout_smoke + 1 < application.arguments().size()) {
    const auto output = application.arguments()[layout_smoke + 1];
    QTimer::singleShot(500, &window, [&window, output] { window.run_layout_smoke(output); });
  }
  const auto connection_smoke=application.arguments().indexOf(QStringLiteral("--physics-connection-smoke"));
  if(connection_smoke>=0&&connection_smoke+1<application.arguments().size()) {
    const auto output=application.arguments()[connection_smoke+1];
    QTimer::singleShot(500,&window,[&window,output]{window.run_physics_connection_smoke(output);});
  }
  if (physics_demo >= 0 && physics_demo + 1 < application.arguments().size()) {
    const auto file = application.arguments()[physics_demo + 1];
    QTimer::singleShot(0, &window, [&window, file] { window.open_physics_demo(file); });
  }
  const auto diagnostic = application.arguments().indexOf(
      QStringLiteral("--path-blur-diagnostic"));
  if (diagnostic >= 0 && diagnostic + 1 < application.arguments().size()) {
    const auto file = application.arguments()[diagnostic + 1];
    QTimer::singleShot(0, &window,
                       [&window, file] { window.run_path_blur_diagnostic(file); });
  }
#if defined(VECTO_LINKED_IMAGES) && defined(_WIN32)
  const auto packing_smoke=application.arguments().indexOf(QStringLiteral("--packing-smoke"));
  if(packing_smoke>=0&&packing_smoke+2<application.arguments().size()) {
    const auto output=application.arguments()[packing_smoke+1], image=application.arguments()[packing_smoke+2];
    QTimer::singleShot(500,&window,[&window,output,image]{window.run_packing_smoke(output,image);});
  }
  const auto image_smoke=application.arguments().indexOf(QStringLiteral("--image-smoke"));
  if(image_smoke>=0&&image_smoke+2<application.arguments().size()) {
    const auto output=application.arguments()[image_smoke+1], source=application.arguments()[image_smoke+2];
    QTimer::singleShot(500,&window,[&window,output,source]{window.run_image_smoke(output,source);});
  }
#endif
  return 0;
}

}  // namespace vecto_desktop
