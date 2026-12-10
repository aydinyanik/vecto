// Installs Alembic output for File > Export 3D Layer (docs/features/alembic.md section 14) in
// builds that link Alembic; the widgets library that runs the export jobs does not link it.
#include "../windows/layer_3d_export_jobs.hpp"
#ifdef VECTO_ALEMBIC
#include "vecto/alembic/layer_3d_writer.hpp"

namespace vecto_desktop {
namespace {
using vecto::ui::windows::Layer3DExportSink;
class AlembicLayer3D final : public Layer3DExportSink {
 public:
  AlembicLayer3D(const std::filesystem::path& path, const vecto::core::Layer3DExportHeader& header)
      : writer_(path, header) {}
  void add(const vecto::core::Layer3DExportFrame& frame) override { writer_.add(frame); }
  void finish() override { writer_.finish(); }

 private:
  vecto::alembic::Layer3DWriter writer_;
};
std::unique_ptr<Layer3DExportSink> make_layer_3d(const std::filesystem::path& path,
                                                 const vecto::core::Layer3DExportHeader& header) {
  return std::make_unique<AlembicLayer3D>(path, header);
}
[[maybe_unused]] const bool installed = [] {
  vecto::ui::windows::set_layer_3d_export_factory(&make_layer_3d);
  return true;
}();
}  // namespace
}  // namespace vecto_desktop
#endif
