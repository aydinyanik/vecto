#include "skia_pdf_writer.hpp"
#include <stdexcept>

#if defined(VECTO_SKIA_PDF_PRINT)
#include "skia_pdf_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkDocument.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkM44.h"
#include "include/core/SkStream.h"
#include "include/docs/SkPDFPrint.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace vecto::renderer {
namespace {
namespace plan = application::pdf;
namespace print = SkPDF::Print;

SkMatrix matrix(const core::AffineTransform& t) {
  return pdf_matrix(t);
}

SkPath sk_path(const core::CanonicalPath& path) {
  return pdf_path(path);
}

SkBlendMode blend(core::BlendMode mode) {
  using core::BlendMode;
  switch (mode) {
    case BlendMode::multiply: return SkBlendMode::kMultiply;
    case BlendMode::screen: return SkBlendMode::kScreen;
    case BlendMode::overlay: return SkBlendMode::kOverlay;
    case BlendMode::darken: return SkBlendMode::kDarken;
    case BlendMode::lighten: return SkBlendMode::kLighten;
    case BlendMode::color_dodge: return SkBlendMode::kColorDodge;
    case BlendMode::color_burn: return SkBlendMode::kColorBurn;
    case BlendMode::hard_light: return SkBlendMode::kHardLight;
    case BlendMode::soft_light: return SkBlendMode::kSoftLight;
    case BlendMode::difference: return SkBlendMode::kDifference;
    case BlendMode::exclusion: return SkBlendMode::kExclusion;
    case BlendMode::hue: return SkBlendMode::kHue;
    case BlendMode::saturation: return SkBlendMode::kSaturation;
    case BlendMode::color: return SkBlendMode::kColor;
    case BlendMode::luminosity: return SkBlendMode::kLuminosity;
    case BlendMode::normal: case BlendMode::pass_through: return SkBlendMode::kSrcOver;
    default: throw std::runtime_error("PDF paint uses a blend mode without a PDF equivalent");
  }
}

sk_sp<SkData> shared_data(std::shared_ptr<const std::vector<std::uint8_t>> bytes) {
  if (!bytes || bytes->empty()) return nullptr;
  auto* keep = new std::shared_ptr<const std::vector<std::uint8_t>>(std::move(bytes));
  return SkData::MakeWithProc((*keep)->data(), (*keep)->size(),
      [](const void*, void* context) { delete static_cast<std::shared_ptr<const std::vector<std::uint8_t>>*>(context); },
      keep);
}
}  // namespace

struct PdfWriter::Impl final {
  SkFILEWStream stream;
  sk_sp<SkDocument> document;
  sk_sp<SkData> rgb, cmyk_source;
  bool finished{};

  // Skia opens UTF-8 paths on every platform (path::c_str() is wide on Windows).
  Impl(const std::filesystem::path& file, const plan::DocumentPlan& p)
      : stream(reinterpret_cast<const char*>(file.u8string().c_str())) {
    if (!stream.isValid()) throw std::runtime_error("Cannot open the PDF staging file");
    rgb = SkData::MakeWithCopy(p.rgb_profile.data(), p.rgb_profile.size());
    if (!p.cmyk_source_profile.empty())
      cmyk_source = SkData::MakeWithCopy(p.cmyk_source_profile.data(), p.cmyk_source_profile.size());
    SkPDF::Metadata meta;
    meta.fTitle = SkString(p.title.c_str());
    meta.fCreator = SkString(p.creator.c_str());
    meta.fProducer = SkString("Vecto (Skia PDF print backend)");
    meta.fCreation = {0, static_cast<uint16_t>(p.year), static_cast<uint8_t>(p.month), 0,
                      static_cast<uint8_t>(p.day), static_cast<uint8_t>(p.hour),
                      static_cast<uint8_t>(p.minute), static_cast<uint8_t>(p.second)};
    meta.fModified = meta.fCreation;
    meta.allowNoJpegs = true;  // Lossless Flate only; no JPEG codecs in this SDK.
    meta.fCompressionLevel = SkPDF::Metadata::CompressionLevel::Default;
    print::DocumentPolicy policy;
    policy.fChecked = true;
    policy.fExplicitOverprintReset = p.print;
    policy.fGroupSpaceSet = true;
    policy.fGroupSpace = p.cmyk_groups ? print::InkSpace::Kind::kCMYK : print::InkSpace::Kind::kRGB;
    policy.fMinorVersion = 6;
    policy.fPDFX4 = p.pdf_x4;
    policy.fTrapped = false;
    policy.fDocumentID = SkString(p.document_id.c_str());
    if (!p.output_profile.empty()) {
      policy.fOutputIntent.fProfile = SkData::MakeWithCopy(p.output_profile.data(), p.output_profile.size());
      policy.fOutputIntent.fOutputConditionIdentifier = SkString(p.output_condition_identifier.c_str());
      policy.fOutputIntent.fOutputCondition = SkString(p.output_condition.c_str());
    }
    document = print::MakeDocument(&stream, meta, policy);
    if (!document) throw std::runtime_error("The Skia PDF print backend could not start a document");
    raise();
  }

  void raise() {
    const auto errors = print::TakeErrors(document.get());
    if (errors.empty()) return;
    std::string message = "PDF backend rejected the page: ";
    message += errors.front().c_str();
    if (errors.size() > 1) message += " (+" + std::to_string(errors.size() - 1) + " more)";
    throw std::runtime_error(message);
  }

  print::InkSpace space(const plan::InkSpace& s) const {
    print::InkSpace out;
    switch (s.kind) {
      case plan::InkSpace::Kind::gray: out.fKind = print::InkSpace::Kind::kGray; break;
      case plan::InkSpace::Kind::rgb: out.fKind = print::InkSpace::Kind::kRGB; break;
      case plan::InkSpace::Kind::cmyk: out.fKind = print::InkSpace::Kind::kCMYK; break;
      case plan::InkSpace::Kind::colorants: out.fKind = print::InkSpace::Kind::kColorants; break;
    }
    if (s.profile == plan::Profile::rgb) out.fProfile = rgb;
    else if (s.profile == plan::Profile::cmyk_source) out.fProfile = cmyk_source;
    for (const auto& c : s.colorants)
      out.fColorants.push_back({SkString(c.name.c_str()), c.alternate_cmyk});
    return out;
  }

  print::PrintPaint paint(const plan::Paint& p, print::Gradient& gradient) const {
    print::PrintPaint out;
    out.fSpace = space(p.space);
    out.fComponents = p.components;
    out.fAlpha = static_cast<float>(std::clamp(p.alpha, 0.0, 1.0));
    out.fBlendMode = blend(p.blend);
    out.fOverprint = p.overprint;
    if (p.gradient) {
      const auto& g = *p.gradient;
      gradient.fType = g.type == plan::Gradient::Type::axial ? print::Gradient::Type::kAxial
                                                             : print::Gradient::Type::kRadial;
      gradient.fTile = g.tile == plan::Gradient::Tile::pad ? print::Gradient::Tile::kPad
          : g.tile == plan::Gradient::Tile::repeat ? print::Gradient::Tile::kRepeat
                                                   : print::Gradient::Tile::kReflect;
      gradient.fGradientToLocal = matrix(g.gradient_to_local);
      gradient.fOffsets = g.offsets;
      gradient.fComponents = g.components;
      gradient.fAlphas = g.alphas;
      out.fGradient = &gradient;
    }
    return out;
  }

  void path(SkCanvas* canvas, const plan::PathOp& op) {
    if (!op.path) return;
    canvas->save();
    canvas->concat(matrix(op.to_page));
    print::Gradient gradient;
    const auto pp = paint(op.paint, gradient);
    if (const auto geometry = pdf_path_geometry(*op.path, op.stroke ? &*op.stroke : nullptr))
      print::DrawPath(document.get(), geometry->path, geometry->style, pp);
    canvas->restore();
  }

  void image(SkCanvas* canvas, const plan::ImageOp& op) {
    const auto& im = op.image;
    print::PrintImage out;
    out.fSpace = space(im.space);
    out.fWidth = static_cast<int>(im.width);
    out.fHeight = static_cast<int>(im.height);
    out.fBitsPerComponent = im.bits;
    out.fSamples = shared_data(im.samples);
    out.fAlpha = shared_data(im.alpha);
    out.fInterpolate = im.interpolate;
    print::PrintPaint compositing;
    compositing.fAlpha = static_cast<float>(std::clamp(op.alpha, 0.0, 1.0));
    compositing.fBlendMode = blend(op.blend);
    canvas->save();
    canvas->concat(matrix(op.to_page));
    const auto& r = op.destination;
    print::DrawImage(document.get(), out,
                     SkRect::MakeXYWH(static_cast<float>(r.x), static_cast<float>(r.y),
                                      static_cast<float>(r.width), static_cast<float>(r.height)),
                     compositing);
    canvas->restore();
  }

  void masked(SkCanvas* canvas, const plan::MaskedPaintOp& op) {
    print::Gradient gradient;
    const auto pp = paint(op.paint, gradient);
    canvas->save();
    canvas->concat(matrix(op.to_page));
    const auto& r = op.destination;
    print::DrawMaskedPaint(document.get(), shared_data(op.coverage), static_cast<int>(op.width),
                           static_cast<int>(op.height),
                           SkRect::MakeXYWH(static_cast<float>(r.x), static_cast<float>(r.y),
                                            static_cast<float>(r.width), static_cast<float>(r.height)),
                           pp);
    canvas->restore();
  }

  void add_page(const plan::PagePlan& page, std::stop_token stop) {
    if (finished) throw std::runtime_error("PDF document is already finished");
    SkCanvas* canvas = document->beginPage(static_cast<float>(page.media_width_pt),
                                           static_cast<float>(page.media_height_pt));
    if (!canvas) throw std::runtime_error("The PDF backend could not start a page");
    print::PageBoxes boxes;
    boxes.fMediaSize = {static_cast<float>(page.media_width_pt), static_cast<float>(page.media_height_pt)};
    const auto box = [](const core::Rect& r) {
      return SkRect::MakeXYWH(static_cast<float>(r.x), static_cast<float>(r.y),
                              static_cast<float>(r.width), static_cast<float>(r.height));
    };
    boxes.fTrimBox = box(page.trim_box_pt);
    if (page.bleed_box_pt.width > 0) boxes.fBleedBox = box(page.bleed_box_pt);
    print::SetPageBoxes(document.get(), boxes);
    std::size_t count{};
    for (const auto& op : page.ops) {
      if ((++count & 63) == 0 && stop.stop_requested()) {
        document->abort();
        throw std::runtime_error("PDF export cancelled");
      }
      std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, plan::PathOp>) path(canvas, value);
        else if constexpr (std::is_same_v<T, plan::ImageOp>) image(canvas, value);
        else if constexpr (std::is_same_v<T, plan::MaskedPaintOp>) masked(canvas, value);
        else if constexpr (std::is_same_v<T, plan::BeginClipOp>) {
          canvas->save();
          for (const auto& clip : value.paths) {
            if (!clip.path) continue;
            // Clips are kept in device space; restore only the matrix.
            const SkM44 previous = canvas->getLocalToDevice();
            canvas->concat(matrix(clip.to_page));
            canvas->clipPath(sk_path(*clip.path), true);
            canvas->setMatrix(previous);
          }
        } else if constexpr (std::is_same_v<T, plan::EndClipOp>) {
          canvas->restore();
        } else if constexpr (std::is_same_v<T, plan::BeginGroupOp>) {
          SkPaint layer;
          layer.setAlphaf(static_cast<float>(std::clamp(value.opacity, 0.0, 1.0)));
          layer.setBlendMode(blend(value.blend));
          canvas->saveLayer(nullptr, &layer);
          if (value.knockout) {
            print::GroupAttributes attributes;
            attributes.fKnockout = true;
            print::SetGroupAttributes(document.get(), attributes);
          }
        } else if constexpr (std::is_same_v<T, plan::EndGroupOp>) {
          canvas->restore();
        }
      }, op);
    }
    raise();
    document->endPage();
    raise();
  }
};

bool pdf_print_backend_available() noexcept { return print::kApiVersion == 1; }

PdfWriter::PdfWriter(const std::filesystem::path& file, const plan::DocumentPlan& p)
    : impl_(std::make_unique<Impl>(file, p)) {}
PdfWriter::~PdfWriter() {
  if (impl_ && !impl_->finished && impl_->document) impl_->document->abort();
}
void PdfWriter::add_page(const plan::PagePlan& page, std::stop_token stop) { impl_->add_page(page, stop); }
void PdfWriter::finish() {
  impl_->document->close();
  impl_->finished = true;
  impl_->stream.flush();
  if (!impl_->stream.isValid()) throw std::runtime_error("Writing the PDF staging file failed");
}

}  // namespace vecto::renderer

#else

namespace vecto::renderer {
struct PdfWriter::Impl final {};
bool pdf_print_backend_available() noexcept { return false; }
PdfWriter::PdfWriter(const std::filesystem::path&, const application::pdf::DocumentPlan&) {
  throw std::runtime_error("PDF export needs the Skia SDK with the Vecto PDF print patches "
                           "(tools/setup_skia_linux.py); this build's Skia has no PDF backend");
}
PdfWriter::~PdfWriter() = default;
void PdfWriter::add_page(const application::pdf::PagePlan&, std::stop_token) {}
void PdfWriter::finish() {}
}  // namespace vecto::renderer

#endif
