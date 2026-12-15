#include "desktop_window.hpp"
#include "crash_notice.hpp"
#include "launch_files.hpp"
#include "../desktop/document_backup_service.hpp"
#ifdef __linux__
#include "../linux/interface_font.hpp"
#endif
#include "vecto/application/document_backups.hpp"
#if defined(_WIN32) || defined(__linux__)
#include "renderer/linux/linux_presenter_log.hpp"
#include <QtCore/QSysInfo>
#endif

#include <QtCore/QFileInfo>
#include <QtGui/QAction>
#include <filesystem>
#ifdef VECTO_DESKTOP_HARNESS
#include "desktop_harness_entry.hpp"
#endif

#ifdef VECTO_GLTF_CANVAS
#include "renderer/gltf/canvas_service.hpp"
#include "renderer/linux/vulkan_transfer_reuse.hpp"
namespace {
void register_gltf_shutdown() {
  auto* application = QCoreApplication::instance();
  QObject::connect(application, &QCoreApplication::aboutToQuit, application,
                   [] {
                     vecto::renderer::gltf::shutdown_canvas();
                     vecto::renderer::linux_platform::TransferMemoryPool::shared().shutdown();
                   });
}
}
Q_COREAPP_STARTUP_FUNCTION(register_gltf_shutdown)
#endif

using namespace vecto_desktop;
#include "desktop_entry.inc"
