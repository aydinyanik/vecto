#include "accessibility_bridge.hpp"
#include "document_cmyk_profile_control.hpp"
#include "calibration_clip_opener.hpp"
#include "lens_preview_binding.hpp"
#include "depth_ai_models.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "matte_model_install.hpp"
#include "screen_loss_recovery.hpp"
#include "video_settings_page.hpp"
#include "startup_splash.hpp"
#include "brush_thumbnail_store.hpp"
#include "idle_prebuilder.hpp"
#include "../../renderer/gpu_shader_cache.hpp"
#include "../../renderer/output_context.hpp"
#include <QDir>
#include <QFile>
#include <chrono>
#include <map>
#include <QStandardPaths>
#include <QSettings>

int main(int argc, char** argv) {
  const auto main_entry = std::chrono::steady_clock::now();
#ifdef _WIN32
  // Preferences live in %APPDATA%\Vecto\Vecto.ini, never in the registry.
  QSettings::setDefaultFormat(QSettings::IniFormat);
#ifdef VECTO_DESKTOP_HARNESS
  // ctest gives each test its own preferences folder, as XDG_CONFIG_HOME does on Linux.
  if (const auto home = qEnvironmentVariable("VECTO_TEST_SETTINGS_HOME"); !home.isEmpty())
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home);
#endif
#endif
  // Native renderer children must not promote the surrounding raster widgets into
  // native windows (X11 or Win32): configuring that tree serializes every panel resize,
  // and on Windows moving a native dock leaves stale copied pixels.
  QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
#ifndef _WIN32
#ifdef VECTO_DESKTOP_HARNESS
  // Smokes drive X11 (xdotool, a private Xephyr display), never the user's session.
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
#else
  // Wayland sessions present natively (HDR-001 needs a native Wayland surface);
  // Qt falls back to XWayland when its Wayland plugin cannot connect.
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    qputenv("QT_QPA_PLATFORM", qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") ? "xcb" : "wayland;xcb");
#endif
#endif
  vecto::ui::windows::initialize_ui_scaling();
  // ICC-008: document CMYK profiles resolve to LittleCMS converters on first use.
  vecto::core::set_cmyk_converter_factory(vecto::ui::windows::make_desktop_cmyk_converter_factory());
  auto application_owner = vecto::ui::windows::motion_path_evidence_application(argc, argv);
  auto& application = *application_owner;
#ifndef VECTO_DESKTOP_HARNESS
  // Explorer double-click, "Open with" and files dropped on Vecto.exe.
  const auto launch_files = launch_documents(application.arguments());
#ifdef _WIN32
  // A Vecto from this executable is already open: it opens the files in new tabs.
  if (forward_to_running_instance(launch_files)) return 0;
#endif
#endif
#ifdef __linux__
  vecto::ui::windows::install_interface_font();
#endif
  // Windows' "fade or slide menus" setting makes Qt roll menus, combo popups and tooltips
  // in with a software animation: the frame and shadow appear before the content. Popups
  // open immediately, as on Linux.
  QApplication::setEffectEnabled(Qt::UI_General, false);
  // Screen-reader support is switched off on every platform (owner decision 2026-11-20): once
  // an assistive client asks, Qt builds and sends accessibility updates for every widget change.
  vecto::ui::windows::disable_accessibility_bridge();
  vecto::ui::windows::install_lens_preview();
  vecto::ui::windows::install_calibration_clip_opener(); // Lens Calibration clip files (TRACK-004)
  vecto::ui::windows::install_screen_loss_recovery();
  vecto::ui::windows::initialize_video_preferences();
#ifndef _WIN32
  if (QGuiApplication::platformName() != QStringLiteral("xcb") &&
      !QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
    std::fprintf(stderr, "Vecto Linux requires Qt xcb (X11/XWayland) or Wayland. Set QT_QPA_PLATFORM=xcb or wayland.\n");
    return 2;
  }
#endif
#ifdef VECTO_DESKTOP_HARNESS
  if (const int status = harness_reject_unsupported(application)) return status;
#else
  // Smoke, stress, demo and diagnostic modes live in vecto-desktop-harness.
  for (const auto& argument : application.arguments()) {
    if (argument.startsWith(QStringLiteral("--")) &&
        (argument.contains(QStringLiteral("-smoke")) || argument.contains(QStringLiteral("-stress")) ||
         argument.contains(QStringLiteral("-demo")) || argument == QStringLiteral("--smoke") ||
         argument == QStringLiteral("--keep-open") || argument == QStringLiteral("--reduced-viewport") ||
         argument == QStringLiteral("--linux-capture") || argument == QStringLiteral("--path-blur-diagnostic"))) {
      std::fprintf(stderr, "%s is a test harness option; run vecto-desktop-harness instead.\n",
                   argument.toLocal8Bit().constData());
      return 2;
    }
  }
#endif
  application.setApplicationName(QStringLiteral("Vecto"));
  application.setOrganizationName(QStringLiteral("Vecto"));
#ifndef _WIN32
  application.setDesktopFileName(QStringLiteral("vecto"));
#endif
  application.setWindowIcon(QIcon(QStringLiteral(":/vecto/brand/vecto-icon.png")));
#ifndef VECTO_DESKTOP_HARNESS
  application.setStyle(new vecto::ui::windows::LucideChevronStyle(application.style()));
  vecto::ui::windows::initialize_ui_theme();
  vecto::ui::windows::StartupSplash splash;
  int startup_checkpoint{};
  // VECTO_STARTUP_TRACE=<file> records each checkpoint's milliseconds since
  // main() and widget count, through the first presented frame, so startup
  // regressions stay attributable.
  const auto startup_trace_path = qEnvironmentVariable("VECTO_STARTUP_TRACE");
  QString startup_trace;
  const auto trace_startup = [&](const QString& label) {
    if (startup_trace_path.isEmpty()) return;
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - main_entry).count();
    startup_trace += QString::number(ms, 'f', 2) + u'\t' + label + u'\t' +
        QString::number(QApplication::allWidgets().size()) + u'\n';
  };
  // Ninety-nine construction checkpoints; the first presented frame completes
  // step 100. Reporting is synchronous and adds no minimum display duration.
  const auto startup_progress = [&splash, &startup_checkpoint, &trace_startup](const QString& status) {
    trace_startup(status);
    splash.set_progress(status, static_cast<double>(++startup_checkpoint) / 100.0);
  };
  splash.start();
#endif
  vecto::ui::windows::configure_matte_segmentation_from_storage();  // Optional AI storage needs the names above.
  vecto::ui::windows::configure_depth_ai_from_storage();
  vecto::ui::windows::configure_tracking_mask_models_from_storage();
#ifndef VECTO_DESKTOP_HARNESS
  // Reports name the exact binary, so their stacks can be symbolized later.
  const QFileInfo executable(QCoreApplication::applicationFilePath());
#if defined(_WIN32) || defined(__linux__)
  const auto data_root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
  if (!data_root.isEmpty()) {
    const auto logs = QDir(data_root).filePath(QStringLiteral("Vecto/logs"));
    const auto build = QStringLiteral("Vecto %1 (built %2) | %3 | %4")
        .arg(QCoreApplication::applicationVersion(), executable.lastModified().toUTC().toString(Qt::ISODate),
             QSysInfo::prettyProductName(), QGuiApplication::platformName());
    vecto::renderer::linux_platform::configure_presenter_log(
        std::filesystem::path(logs.toStdU16String()), build.toStdString());
  }
#endif
  const auto crash_directory = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                                   .filePath(QStringLiteral("Vecto/crashes"));
  const auto crash_endings = vecto::ui::windows::CrashReporter::start(
      std::filesystem::path(crash_directory.toStdWString()),
      (executable.filePath() + QStringLiteral(" (built ") + executable.lastModified().toString(Qt::ISODate) + QLatin1Char(')')).toStdString());
  startup_progress(QStringLiteral("Preparing rendering resources..."));
#endif
  // Before any canvas creates its Ganesh context; a later launch skips shader compiles.
  vecto::renderer::gpu_shader_cache().set_directory(
      QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation))
          .filePath(QStringLiteral("Vecto/gpu-shaders")).toStdString());
  // Driver loading and device creation overlap widget construction.
  const auto gpu_device_preparation = vecto::renderer::prepare_canvas_gpu_device();
#ifdef VECTO_DESKTOP_HARNESS
  std::unique_ptr<QTemporaryDir> recent_test_settings;
  if (!harness_isolate_settings(application, recent_test_settings)) return 2;
  application.setStyle(new vecto::ui::windows::LucideChevronStyle(application.style()));
  vecto::ui::windows::initialize_ui_theme();
#endif
#ifdef VECTO_DESKTOP_HARNESS
  DesktopHarnessWindow window(harness_smoke_window(application));
#else
  // Stored thumbnails load during startup; any that must be rendered wait for the first frame.
  vecto::ui::windows::BrushThumbnailStore::shared().defer_rendering();
  VectoWindow window(false, startup_progress);
  startup_progress(QStringLiteral("Starting rendering engine..."));
#endif
  window.show();
#ifndef VECTO_DESKTOP_HARNESS
  trace_startup(QStringLiteral("Window shown"));
  splash.finish_when_ready(window, [&window, &trace_startup, &startup_trace, &startup_trace_path] {
    // Reveal the existing renderer error UI too; a failure must not strand the
    // user behind an indefinite loading screen.
    const bool ready = window.canvas().metrics().frames_presented > 0 || window.canvas().renderer_failed();
    if (ready) {
      vecto::ui::windows::BrushThumbnailStore::shared().start_rendering();
      vecto::ui::windows::IdlePrebuilder::shared().start();
    }
    if (ready && !startup_trace_path.isEmpty()) {
      trace_startup(QStringLiteral("Ready"));
      // Widget classes by count: which controls make the startup trees heavy.
      std::map<QString, int> classes;
      for (const auto* widget : QApplication::allWidgets())
        ++classes[QString::fromLatin1(widget->metaObject()->className()) + (widget->isVisible() ? u'+' : u'-')];
      for (const auto& [name, count] : classes)
        startup_trace += QStringLiteral("#\t") + name + u'\t' + QString::number(count) + u'\n';
      if (QFile file(startup_trace_path); file.open(QIODevice::WriteOnly | QIODevice::Truncate)) file.write(startup_trace.toUtf8());
    }
    return ready;
  });
#endif
#ifdef VECTO_DESKTOP_HARNESS
  if (const int status = harness_schedule(application, window)) return status;
#elif !defined(_WIN32)
  // tools/launch_desktop_linux.py waits for this readiness file.
  const auto ready_argument = application.arguments().indexOf(QStringLiteral("--linux-ready-file"));
  if (ready_argument >= 0) {
    if (ready_argument + 1 >= application.arguments().size() ||
        application.arguments()[ready_argument + 1].startsWith(QStringLiteral("--"))) {
      std::fprintf(stderr, "--linux-ready-file requires an output path.\n");
      return 2;
    }
    const auto ready = application.arguments()[ready_argument + 1];
    QTimer::singleShot(0, &window, [&window, ready] { window.begin_linux_validation(false, ready, {}); });
  }
#endif
#ifndef VECTO_DESKTOP_HARNESS
#ifdef _WIN32
  accept_forwarded_documents(window);
#endif
  if (!launch_files.isEmpty())
    QTimer::singleShot(0, &window, [&window, launch_files] { window.open_launch_documents(launch_files); });
#endif
  if (application.arguments().contains(QStringLiteral("--open-font-manager")))
    QTimer::singleShot(0, &window, [&window] { window.show_font_manager(); });
#ifndef VECTO_DESKTOP_HARNESS
  if (!crash_endings.empty())
    QTimer::singleShot(0, &window, [&window, &crash_endings, crash_directory] {
      // Offers the backups the crashed session left, through the File menu command.
      auto* restore = window.findChild<QAction*>(QStringLiteral("RestoreBackupMenuAction"));
      const auto folders = vecto_desktop::backup_search_folders();
      std::function<void()> restore_backup;
      if (restore && !vecto::application::list_backups(folders).empty()) restore_backup = [restore] { restore->trigger(); };
      vecto::ui::windows::show_crash_notice(&window, crash_endings, crash_directory, restore_backup);
    });
  const int status = application.exec();
  // Analysis workers must end before static destruction tears down their job queue.
  vecto::core::stop_depth_ai_analyses();
  vecto::ui::windows::CrashReporter::finish();
  return status;
#else
  const int status = application.exec();
  vecto::core::stop_depth_ai_analyses();
  return status;
#endif
}
