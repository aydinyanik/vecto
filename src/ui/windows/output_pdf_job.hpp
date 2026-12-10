#pragma once
#include "../../application/pdf_output_job.hpp"
#include <QString>

namespace vecto::ui::windows {
using application::PdfJobResult;
using application::combined_pdf_pages;
using application::export_pdf;
// Completion report: counts, preflight findings and the preview caveat.
QString pdf_completion_message(const PdfJobResult&, std::int64_t frame);
}  // namespace vecto::ui::windows
