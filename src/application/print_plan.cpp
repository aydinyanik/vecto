#include "vecto/application/print_plan.hpp"
#include "vecto/application/pdf_plan.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <set>
#include <type_traits>

namespace vecto::application {
namespace {
core::AffineTransform compose(const core::AffineTransform& a, const core::AffineTransform& b) {
  return {a.a * b.a + a.c * b.b, a.b * b.a + a.d * b.b,
          a.a * b.c + a.c * b.d, a.b * b.c + a.d * b.d,
          a.a * b.tx + a.c * b.ty + a.tx, a.b * b.tx + a.d * b.ty + a.ty};
}
void positive(double value) {
  if (!std::isfinite(value) || value <= 0 || value > 100000)
    throw std::runtime_error("Print dimensions must be finite, positive and at most 100000 points");
}
}

unsigned print_sheet_index(unsigned page, unsigned sheets, unsigned copies,
                           bool collate, bool reverse_order) {
  if (copies < 1 || copies > 999 || sheets == 0 || page / copies >= sheets)
    throw std::runtime_error("Print page is outside the delivered sheet sequence");
  const auto sheet = collate ? page % sheets : page / copies;
  return reverse_order ? sheets - 1 - sheet : sheet;
}

unsigned print_side_count(unsigned source_sides, PrintSides sides) {
  if (source_sides == 0 || source_sides > 2000)
    throw std::runtime_error("Print layouts require 1 to 2000 source sides");
  switch (sides) {
    case PrintSides::one_sided: return source_sides;
    case PrintSides::long_edge:
    case PrintSides::short_edge: return ((source_sides + 1) / 2) * 2;
  }
  throw std::runtime_error("Unknown print sides mode");
}

std::string_view print_sides_name(PrintSides sides) {
  switch (sides) {
    case PrintSides::one_sided: return "one-sided";
    case PrintSides::long_edge: return "two-sided-long-edge";
    case PrintSides::short_edge: return "two-sided-short-edge";
  }
  throw std::runtime_error("Unknown print sides mode");
}

std::optional<unsigned> print_side_index(unsigned delivered, unsigned source_sides,
    unsigned copies, bool collate, bool reverse_order, PrintSides sides) {
  const unsigned stride = sides == PrintSides::one_sided ? 1 : 2;
  const auto sheets = print_side_count(source_sides, sides) / stride;
  const auto sheet = print_sheet_index(delivered / stride, sheets, copies, collate, reverse_order);
  const auto source = sheet * stride + delivered % stride;
  return source < source_sides ? std::optional<unsigned>{source} : std::nullopt;
}

std::vector<PrintPlacement> plan_print(std::span<const PrintPage> pages, const PrintSettings& settings) {
  if (pages.empty() || pages.size() > 2000)
    throw std::runtime_error("Choose between 1 and 2000 print items");
  if (settings.poster) {
    if (settings.booklet || settings.paired_cards || settings.sides != PrintSides::one_sided)
      throw std::runtime_error("Poster tiles require one-sided output without another imposition mode");
    if (settings.scaling != PrintScale::actual && settings.scaling != PrintScale::custom)
      throw std::runtime_error("Choose Actual size or a custom physical scale for poster tiling");
    if (settings.offset_x != 0 || settings.offset_y != 0)
      throw std::runtime_error("Poster tiling requires zero placement offsets; edit the artwork for a content offset");
    if (!std::isfinite(settings.poster_overlap) || settings.poster_overlap < 0 || settings.poster_overlap > 283.46456693)
      throw std::runtime_error("Poster overlap must be between zero and 100 mm");
    if (!std::isfinite(settings.bleed) || settings.bleed < 0 || settings.bleed > 10000 ||
        (settings.trim_marks && (settings.mark_length <= 0 || settings.mark_width <= 0)))
      throw std::runtime_error("Poster bleed and mark geometry are invalid");
    auto base = settings;
    base.poster = false;
    base.rows = base.columns = 1;
    base.auto_rotate = false;
    base.trim_marks = false;
    base.bleed = 0;
    base.scaling = PrintScale::actual;
    const PrintPage unit{"tile", 1, 1};
    const auto sample = plan_print(std::span(&unit, 1), base).front();
    const double padding = settings.trim_marks ? settings.mark_offset + settings.mark_length + settings.mark_width / 2 : 5;
    const core::Rect window{sample.cell.x + padding, sample.cell.y + padding,
        sample.cell.width - 2 * padding, sample.cell.height - 2 * padding - 12};
    if (window.width <= settings.poster_overlap + 1 || window.height <= settings.poster_overlap + 1)
      throw std::runtime_error("Paper is too small for the tile overlap, margins, marks and assembly label");
    const double scale = settings.scaling == PrintScale::custom ? settings.percent / 100 : 1;
    std::vector<PrintPlacement> result;
    for (std::size_t index = 0; index < pages.size(); ++index) {
      const auto& page = pages[index];
      positive(page.width);
      positive(page.height);
      const double full_w = (page.width + 2 * settings.bleed) * scale;
      const double full_h = (page.height + 2 * settings.bleed) * scale;
      const double columns = 1 + std::ceil(std::max(0.0, full_w - window.width) / (window.width - settings.poster_overlap));
      const double rows = 1 + std::ceil(std::max(0.0, full_h - window.height) / (window.height - settings.poster_overlap));
      if (columns * rows > 2000 - result.size())
        throw std::runtime_error("Poster layout exceeds the 2000-tile budget; reduce scale or use larger paper");
      for (unsigned row = 0; row < static_cast<unsigned>(rows); ++row) {
        for (unsigned column = 0; column < static_cast<unsigned>(columns); ++column) {
          PrintPlacement p = sample;
          p.source = page;
          p.source_index = static_cast<unsigned>(index);
          p.scale = scale;
          p.clipped = false; // Tiling is intentional, not an accidental crop.
          p.bleed = settings.bleed;
          p.trim_marks = settings.trim_marks;
          p.tile_number = static_cast<unsigned>(result.size()) + 1;
          p.tile_row = row + 1;
          p.tile_column = column + 1;
          p.tile_rows = static_cast<unsigned>(rows);
          p.tile_columns = static_cast<unsigned>(columns);
          p.tile_window = window;
          p.page_to_sheet = {scale, 0, 0, scale,
              window.x + settings.bleed * scale - column * (window.width - settings.poster_overlap),
              window.y + settings.bleed * scale - row * (window.height - settings.poster_overlap)};
          p.label_origin = {window.x, sample.cell.y + sample.cell.height - 10};
          result.push_back(std::move(p));
        }
      }
    }
    const auto total = static_cast<unsigned>(result.size());
    std::set<unsigned> selected;
    for (const auto tile : settings.poster_tiles) {
      if (tile == 0 || tile > total || !selected.insert(tile).second)
        throw std::runtime_error("Poster tile selection contains an unavailable or repeated tile number");
    }
    if (!selected.empty()) {
      std::erase_if(result, [&](const auto& p) { return !selected.contains(p.tile_number); });
    }
    for (unsigned i = 0; i < result.size(); ++i) {
      auto& p = result[i];
      p.sheet_index = i;
      p.tile_count = total;
      p.tile_label = "A" + std::to_string(p.source_index + 1) + " R" + std::to_string(p.tile_row) + "/" +
          std::to_string(p.tile_rows) + " C" + std::to_string(p.tile_column) + "/" + std::to_string(p.tile_columns) +
          " - tile " + std::to_string(p.tile_number) + "/" + std::to_string(total);
    }
    return result;
  }
  if (settings.paired_cards) {
    if (settings.booklet || settings.sides == PrintSides::one_sided || pages.size() % 2)
      throw std::runtime_error("Paired cards require duplex and two artboards with equal quantities");
    const auto count = pages.size() / 2;
    for (std::size_t i = 0; i < pages.size(); ++i) {
      const auto& expected = pages[i < count ? 0 : count];
      if (pages.front().artboard == pages[count].artboard || pages[i].artboard != expected.artboard ||
          std::abs(pages[i].width - pages.front().width) > 1e-7 ||
          std::abs(pages[i].height - pages.front().height) > 1e-7)
        throw std::runtime_error("Choose one front and one back artboard with equal trim sizes and quantities");
    }
    auto grid = settings;
    grid.paired_cards = false;
    grid.auto_rotate = false;
    auto front = plan_print(pages.first(count), grid);
    auto back = plan_print(pages.subspan(count), grid);
    const bool reflect_x = (settings.sides == PrintSides::long_edge) != settings.landscape;
    std::vector<PrintPlacement> result;
    result.reserve(pages.size());
    for (std::size_t i = 0; i < count; ++i) {
      front[i].sheet_index *= 2;
      auto& p = back[i];
      p.sheet_index = front[i].sheet_index + 1;
      p.source_index += static_cast<unsigned>(count);
      const auto original = p.cell;
      if (reflect_x) {
        p.cell.x = p.media.width - original.x - original.width;
        p.page_to_sheet.tx += p.cell.x - original.x - 2 * settings.offset_x;
      } else {
        p.cell.y = p.media.height - original.y - original.height;
        p.page_to_sheet.ty += p.cell.y - original.y - 2 * settings.offset_y;
      }
      if (p.cell.x < p.media.left - 1e-7 || p.cell.y < p.media.top - 1e-7 ||
          p.cell.x + p.cell.width > p.media.width - p.media.right + 1e-7 ||
          p.cell.y + p.cell.height > p.media.height - p.media.bottom + 1e-7)
        throw std::runtime_error("Reflected card backs cross printer margins; increase the layout margin or choose PDF");
      result.push_back(std::move(front[i]));
      result.push_back(std::move(p));
    }
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
      return a.sheet_index < b.sheet_index;
    });
    return result;
  }
  if (settings.booklet) {
    if (settings.signature_pages < 4 || settings.signature_pages > 64 || settings.signature_pages % 4)
      throw std::runtime_error("Booklet signatures must contain 4 to 64 pages in multiples of four");
    if (!std::isfinite(settings.creep) || settings.creep < 0 || settings.creep > 72)
      throw std::runtime_error("Booklet creep must be between zero and 72 points");
    const auto flip = settings.landscape ? PrintSides::short_edge : PrintSides::long_edge;
    if (settings.sides != flip)
      throw std::runtime_error("Side-by-side booklets require short-edge duplex on landscape paper or long-edge duplex on portrait paper");
    for (const auto& page : pages)
      if (std::abs(page.width - pages.front().width) > 1e-7 ||
          std::abs(page.height - pages.front().height) > 1e-7)
        throw std::runtime_error("Booklet pages must have equal trim sizes; normalize the artboards explicitly");
    auto grid = settings;
    grid.booklet = false;
    grid.rows = 1;
    grid.columns = 2;
    grid.auto_rotate = false;
    std::vector<PrintPlacement> result;
    unsigned side_base = 0;
    unsigned signature = 0;
    for (unsigned first = 0; first < pages.size(); first += settings.signature_pages, ++signature) {
      const auto count = std::min(settings.signature_pages, static_cast<unsigned>(pages.size()) - first);
      const auto padded = ((count + 3) / 4) * 4;
      std::vector<PrintPage> ordered;
      std::vector<unsigned> indices;
      for (unsigned sheet = 0; sheet < padded / 4; ++sheet) {
        const unsigned folios[]{padded - 1 - 2 * sheet, 2 * sheet, 2 * sheet + 1, padded - 2 - 2 * sheet};
        for (unsigned slot = 0; slot < 4; ++slot) {
          const auto folio = folios[settings.right_binding ? slot ^ 1U : slot];
          indices.push_back(folio);
          ordered.push_back(folio < count ? pages[first + folio] :
              PrintPage{{}, pages.front().width, pages.front().height});
        }
      }
      auto placements = plan_print(ordered, grid);
      for (unsigned i = 0; i < placements.size(); ++i) {
        auto& placement = placements[i];
        placement.source_index = indices[i] < count ? first + indices[i] : 0;
        placement.blank = indices[i] >= count;
        placement.signature_index = signature;
        placement.sheet_index += side_base;
        if (placement.blank) {
          placement.trim_marks = false;
          placement.clipped = false;
        } else if (padded > 4) {
          const double shift = settings.creep * (i / 4) / (padded / 4 - 1);
          placement.content_offset_x = (i % 2 == 0 ? shift : -shift) / placement.scale;
        }
        result.push_back(std::move(placement));
      }
      side_base += padded / 2;
    }
    if (result.size() > 2000) throw std::runtime_error("Booklet blanks exceed the 2000-slot layout budget");
    return result;
  }
  if (settings.copies < 1 || settings.copies > 999)
    throw std::runtime_error("Copies must be between 1 and 999");
  if (!std::isfinite(settings.percent) || settings.percent < 1 || settings.percent > 1000)
    throw std::runtime_error("Custom print scale must be between 1% and 1000%");
  if (settings.rows < 1 || settings.rows > 20 || settings.columns < 1 || settings.columns > 20)
    throw std::runtime_error("Rows and columns must be between 1 and 20");
  for (double value : {settings.gap_x, settings.gap_y, settings.margin, settings.bleed,
                       settings.mark_offset, settings.mark_length, settings.mark_width}) {
    if (!std::isfinite(value) || value < 0 || value > 10000)
      throw std::runtime_error("Layout distances must be finite and nonnegative");
  }
  if (!std::isfinite(settings.offset_x) || !std::isfinite(settings.offset_y) ||
      std::abs(settings.offset_x) > 10000 || std::abs(settings.offset_y) > 10000)
    throw std::runtime_error("Placement offsets are outside the supported range");
  if (settings.trim_marks && (settings.mark_length <= 0 || settings.mark_width <= 0))
    throw std::runtime_error("Trim marks require positive length and line weight");
  auto m = settings.media;
  if ((m.width > m.height) != settings.landscape) {
    std::swap(m.width, m.height);
    const auto previous = m;
    m.left = previous.bottom;
    m.top = previous.left;
    m.right = previous.top;
    m.bottom = previous.right;
  }
  positive(m.width);
  positive(m.height);
  for (const double margin : {m.left, m.top, m.right, m.bottom}) {
    if (!std::isfinite(margin) || margin < 0)
      throw std::runtime_error("Printer margins are missing or invalid; refresh the printer or choose PDF");
  }
  const double available_w = (m.width - m.left - m.right - 2 * settings.margin -
      (settings.columns - 1) * settings.gap_x) / settings.columns;
  const double available_h = (m.height - m.top - m.bottom - 2 * settings.margin -
      (settings.rows - 1) * settings.gap_y) / settings.rows;
  positive(available_w);
  positive(available_h);
  std::vector<PrintPlacement> result;
  result.reserve(pages.size());
  for (std::size_t index = 0; index < pages.size(); ++index) {
    const auto& page = pages[index];
    positive(page.width);
    positive(page.height);
    const double marks = settings.trim_marks ? settings.mark_offset + settings.mark_length + settings.mark_width / 2 : 0;
    const double fitting_w = available_w - 2 * marks;
    const double fitting_h = available_h - 2 * marks;
    positive(fitting_w);
    positive(fitting_h);
    const double full_w = page.width + 2 * settings.bleed;
    const double full_h = page.height + 2 * settings.bleed;
    const double normal = std::min(fitting_w / full_w, fitting_h / full_h);
    const double rotated = std::min(fitting_w / full_h, fitting_h / full_w);
    PrintPlacement p;
    p.source_index = static_cast<unsigned>(index);
    p.source = page;
    p.media = m;
    const auto slot = static_cast<unsigned>(index) % (settings.rows * settings.columns);
    p.sheet_index = static_cast<unsigned>(index) / (settings.rows * settings.columns);
    p.cell = {m.left + settings.margin + (slot % settings.columns) * (available_w + settings.gap_x),
              m.top + settings.margin + (slot / settings.columns) * (available_h + settings.gap_y),
              available_w, available_h};
    p.bleed = settings.bleed;
    p.trim_marks = settings.trim_marks;
    p.mark_offset = settings.mark_offset;
    p.mark_length = settings.mark_length;
    p.mark_width = settings.mark_width;
    p.rotated = settings.auto_rotate && rotated > normal + 1e-9 && normal < 1;
    const double fit = p.rotated ? rotated : normal;
    switch (settings.scaling) {
      case PrintScale::actual: p.scale = 1; break;
      case PrintScale::shrink: p.scale = std::min(1.0, fit); break;
      case PrintScale::fit: p.scale = fit; break;
      case PrintScale::custom: p.scale = settings.percent / 100; break;
      default: throw std::runtime_error("Unknown print scaling mode");
    }
    const double w = (p.rotated ? page.height : page.width) * p.scale;
    const double h = (p.rotated ? page.width : page.height) * p.scale;
    const double x = p.cell.x + (available_w - w) / 2 + settings.offset_x;
    const double y = p.cell.y + (available_h - h) / 2 + settings.offset_y;
    const double clearance = settings.bleed * p.scale + marks;
    p.clipped = x - clearance < p.cell.x - 1e-7 || y - clearance < p.cell.y - 1e-7 ||
        x + w + clearance > p.cell.x + available_w + 1e-7 ||
        y + h + clearance > p.cell.y + available_h + 1e-7;
    p.page_to_sheet = p.rotated
        ? core::AffineTransform{0, p.scale, -p.scale, 0, x + w, y}
        : core::AffineTransform{p.scale, 0, 0, p.scale, x, y};
    result.push_back(std::move(p));
  }
  return result;
}

std::vector<PrintMark> print_trim_marks(const PrintPlacement& p) {
  if (!p.trim_marks) return {};
  const double w = p.tile_rows ? p.tile_window.width : (p.rotated ? p.source.height : p.source.width) * p.scale;
  const double h = p.tile_rows ? p.tile_window.height : (p.rotated ? p.source.width : p.source.height) * p.scale;
  const double x = p.tile_rows ? p.tile_window.x : p.page_to_sheet.tx - (p.rotated ? w : 0);
  const double y = p.tile_rows ? p.tile_window.y : p.page_to_sheet.ty;
  const double gap = p.mark_offset + (p.tile_rows ? 0 : p.bleed * p.scale);
  std::vector<PrintMark> result;
  for (double edge : {x, x + w}) {
    result.push_back({{edge, y - gap - p.mark_length}, {edge, y - gap}});
    result.push_back({{edge, y + h + gap}, {edge, y + h + gap + p.mark_length}});
  }
  for (double edge : {y, y + h}) {
    result.push_back({{x - gap - p.mark_length, edge}, {x - gap, edge}});
    result.push_back({{x + w + gap, edge}, {x + w + gap + p.mark_length, edge}});
  }
  return result;
}

void place_print_page(pdf::PagePlan& page, const PrintPlacement& placement) {
  // A changed sampled artboard must not silently use the old preview's transform.
  if (std::abs(page.media_width_pt - (placement.source.width + 2 * placement.bleed)) > 1e-5 ||
      std::abs(page.media_height_pt - (placement.source.height + 2 * placement.bleed)) > 1e-5)
    throw std::runtime_error("Captured page size differs from print layout; recapture the job");
  const auto transform = compose(placement.page_to_sheet,
      core::AffineTransform{1, 0, 0, 1, placement.content_offset_x - placement.bleed, -placement.bleed});
  for (auto& op : page.ops) {
    std::visit([&](auto& value) {
      using T = std::decay_t<decltype(value)>;
      if constexpr (std::is_same_v<T, pdf::PathOp> || std::is_same_v<T, pdf::ImageOp> ||
                    std::is_same_v<T, pdf::MaskedPaintOp>) {
        value.to_page = compose(transform, value.to_page);
      } else if constexpr (std::is_same_v<T, pdf::BeginClipOp>) {
        for (auto& clip : value.paths)
          clip.to_page = compose(transform, clip.to_page);
      }
    }, op);
  }
  const auto rectangle = [](core::Rect bounds) {
    auto path = std::make_shared<core::CanonicalPath>();
    path->elements = {{core::PathVerb::move, {{{bounds.x, bounds.y}}}},
        {core::PathVerb::line, {{{bounds.x + bounds.width, bounds.y}}}},
        {core::PathVerb::line, {{{bounds.x + bounds.width, bounds.y + bounds.height}}}},
        {core::PathVerb::line, {{{bounds.x, bounds.y + bounds.height}}}}, {core::PathVerb::close, {}}};
    return path;
  };
  const auto bleed_clip = rectangle({-placement.bleed, -placement.bleed,
      placement.source.width + 2 * placement.bleed, placement.source.height + 2 * placement.bleed});
  page.ops.insert(page.ops.begin(), pdf::BeginGroupOp{});
  if (placement.tile_rows)
    page.ops.insert(page.ops.begin(), pdf::BeginClipOp{{pdf::ClipPath{rectangle(placement.tile_window), {}}}});
  page.ops.insert(page.ops.begin(), pdf::BeginClipOp{{pdf::ClipPath{bleed_clip, placement.page_to_sheet}}});
  page.ops.insert(page.ops.begin(), pdf::BeginClipOp{{pdf::ClipPath{rectangle(placement.cell), {}}}});
  page.ops.push_back(pdf::EndGroupOp{});
  if (placement.tile_rows) page.ops.push_back(pdf::EndClipOp{});
  page.ops.push_back(pdf::EndClipOp{});
  for (const auto& mark : print_trim_marks(placement)) {
    auto path = std::make_shared<core::CanonicalPath>();
    path->elements = {{core::PathVerb::move, {{mark.from}}}, {core::PathVerb::line, {{mark.to}}}};
    pdf::PathOp op;
    op.path = std::move(path);
    op.paint.space.kind = pdf::InkSpace::Kind::gray;
    op.paint.components.assign(1, 0.0f);
    op.stroke = pdf::Stroke{};
    op.stroke->width = placement.mark_width;
    page.ops.push_back(std::move(op));
  }
  if (placement.label_path) {
    pdf::PathOp label;
    label.path = placement.label_path;
    label.to_page.tx = placement.label_origin.x - label.path->bounds.x;
    label.to_page.ty = placement.label_origin.y - label.path->bounds.y;
    label.paint.space.kind = pdf::InkSpace::Kind::gray;
    label.paint.components.assign(1, 0.0f);
    page.ops.push_back(std::move(label));
  }
  page.ops.push_back(pdf::EndClipOp{});
  page.media_width_pt = placement.media.width;
  page.media_height_pt = placement.media.height;
  page.trim_box_pt = {0, 0, page.media_width_pt, page.media_height_pt};
  page.bleed_box_pt = {};
}
}  // namespace vecto::application
