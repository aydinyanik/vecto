#pragma once
#include <QtCore/QJsonObject>
#include <span>
#include <stop_token>

namespace vecto::application { struct OutputBatchFile; }
namespace vecto_desktop {
QJsonObject print_provenance(std::span<const vecto::application::OutputBatchFile>, std::stop_token);
}
