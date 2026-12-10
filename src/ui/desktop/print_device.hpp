#pragma once
#include "vecto/application/print_plan.hpp"
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <stop_token>
#include <stdexcept>
#include <vector>

namespace vecto_desktop {
class PrintSubmissionUncertain final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};
struct PrintStock final {
  vecto::application::PrintMedia media;
  QString source, type;
  int weight_gsm{};
  bool ready{};
};
struct PrintDevice final {
  QString name, diagnostic, default_media, observed_at;
  std::vector<vecto::application::PrintMedia> media;
  bool is_default{}, accepts_jobs{}, grayscale{}, color{};
  QStringList sides;
  std::vector<PrintStock> stock;
};
struct PrintDevices final {
  std::vector<PrintDevice> devices;
  QString diagnostic;
};
// Worker-only CUPS boundary. Subprocesses have deadlines and bounded responses.
PrintDevices discover_print_devices(std::stop_token);
PrintDevice describe_print_device(const QString& name, std::stop_token);
vecto::application::PrintMedia resolve_print_media(const PrintDevice&, const QString& media,
                                                 const QString& source, const QString& type);
QString submit_print_device(const PrintDevice&, const vecto::application::PrintSettings&,
                           bool grayscale, const QString& pdf, std::stop_token);
QString print_device_status(const QString& job, std::stop_token);
void cancel_print_device(const QString& job, std::stop_token);
}  // namespace vecto_desktop
