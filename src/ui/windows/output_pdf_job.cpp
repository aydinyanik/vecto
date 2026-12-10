#include "output_pdf_job.hpp"

namespace vecto::ui::windows {

QString pdf_completion_message(const PdfJobResult& result, std::int64_t frame) {
  const auto& s = result.stats;
  auto message = QStringLiteral("Completed · PDF frame %1 · %2 page(s) · %3 KB\n%4\n"
      "%5 vector paths · %6 gradients · %7 images · %8 rasterized scopes · %9 bitmap fills")
      .arg(frame).arg(result.pages).arg(double(result.bytes) / 1024.0, 0, 'f', 1)
      .arg(QString::fromStdWString(result.path.wstring()))
      .arg(s.vector_paths).arg(s.gradients).arg(s.images).arg(s.raster_scopes).arg(s.raster_fills);
  if (s.outlined_text_runs) message += QStringLiteral("\nText outlined (%1 runs); live PDF text is not available").arg(s.outlined_text_runs);
  if (s.overprint_paints) message += QStringLiteral("\n%1 overprinting paints").arg(s.overprint_paints);
  if (s.process_conversions) message += QStringLiteral("\n%1 paints converted to process color").arg(s.process_conversions);
  std::size_t shown = 0;
  for (const auto& finding : result.findings) {
    if (shown++ == 4) { message += QStringLiteral("\n…"); break; }
    message += QStringLiteral("\nPreflight: ") + QString::fromStdString(finding.message);
  }
  message += QStringLiteral("\nScene preview, not the exported PDF or its plates");
  return message;
}

}  // namespace vecto::ui::windows
