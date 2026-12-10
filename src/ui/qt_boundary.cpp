#include "vecto/platform/qt_boundary.hpp"

#include <QtCore/qglobal.h>

namespace vecto::platform {

std::string_view qt_runtime_version() noexcept { return qVersion(); }

}  // namespace vecto::platform
