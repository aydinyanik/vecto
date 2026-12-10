#include "vecto/core/barcode.hpp"

#include <zint.h>

#include <algorithm>
#include <initializer_list>

namespace vecto::core {
namespace {

bool one_of(int value, std::initializer_list<int> values) noexcept {
  return std::ranges::find(values, value) != values.end();
}

bool composite(int type) noexcept {
  return (type >= BARCODE_GS1_128_CC && type <= BARCODE_DBAR_EXPSTK_CC) ||
      type == BARCODE_EAN8_CC || type == BARCODE_EAN13_CC;
}

// Symbologies whose content is always GS1 data, whatever the Input Mode.
bool implicit_gs1(int type) noexcept {
  return composite(type) || one_of(type, {BARCODE_GS1_128, BARCODE_DBAR_OMN, BARCODE_DBAR_LTD,
      BARCODE_DBAR_EXP, BARCODE_DBAR_STK, BARCODE_DBAR_OMNSTK, BARCODE_DBAR_EXPSTK});
}

std::string_view first_option(int type) noexcept {
  if (one_of(type, {BARCODE_CODE16K, BARCODE_CODE49})) {
    return "Minimum Rows";
  }
  if (one_of(type, {BARCODE_CODABLOCKF, BARCODE_HIBC_BLOCKF})) {
    return "Rows";
  }
  if (one_of(type, {BARCODE_PDF417, BARCODE_PDF417COMP, BARCODE_AZTEC, BARCODE_HIBC_PDF,
                    BARCODE_HIBC_AZTEC, BARCODE_HANXIN, BARCODE_GRIDMATRIX, BARCODE_ULTRA})) {
    return "Error Correction";
  }
  if (type == BARCODE_MAXICODE) {
    return "MaxiCode Mode";
  }
  if (composite(type)) {
    return "Composite Component";
  }
  return {};
}

std::string_view second_option(int type) noexcept {
  if (one_of(type, {BARCODE_CODE11, BARCODE_C25STANDARD, BARCODE_C25INTER, BARCODE_C25IATA,
                    BARCODE_C25LOGIC, BARCODE_C25IND, BARCODE_CODE39, BARCODE_EXCODE39,
                    BARCODE_CODABAR, BARCODE_CODE93, BARCODE_MSI_PLESSEY, BARCODE_LOGMARS,
                    BARCODE_PLESSEY})) {
    return "Check Digits";
  }
  if (one_of(type, {BARCODE_EAN8, BARCODE_EAN13, BARCODE_UPCA,
                    BARCODE_UPCA_CHK, BARCODE_UPCE, BARCODE_UPCE_CHK, BARCODE_ISBNX,
                    BARCODE_UPCA_CC, BARCODE_UPCE_CC, BARCODE_EAN8_CC,
                    BARCODE_EAN13_CC})) {
    return "Add-on Gap";
  }
  if (one_of(type, {BARCODE_PDF417, BARCODE_PDF417COMP, BARCODE_CODABLOCKF, BARCODE_DBAR_EXPSTK,
                    BARCODE_MICROPDF417, BARCODE_HIBC_PDF, BARCODE_HIBC_MICPDF,
                    BARCODE_HIBC_BLOCKF, BARCODE_DOTCODE, BARCODE_DBAR_EXPSTK_CC})) {
    return "Columns";
  }
  if (one_of(type, {BARCODE_DATAMATRIX, BARCODE_AZTEC, BARCODE_HIBC_DM, BARCODE_HIBC_AZTEC,
                    BARCODE_HANXIN, BARCODE_MAILMARK_2D, BARCODE_CODEONE, BARCODE_GRIDMATRIX})) {
    return "Symbol Size";
  }
  switch (type) {
    case BARCODE_PZN:
      return "PZN Format";
    case BARCODE_MAXICODE:
      return "SCM Version";
    case BARCODE_VIN:
      return "Import Prefix";
    case BARCODE_DAFT:
      return "Tracker Ratio (‰)";
    case BARCODE_DPD:
      return "DPD Format";
    case BARCODE_CHANNEL:
      return "Channels";
    case BARCODE_ULTRA:
      return "Revision";
    default:
      return {};
  }
}

}  // namespace

std::string_view barcode_property_label(std::string_view id, const BarcodeIntent& intent) noexcept {
  if (id == "primitive.barcode.encoding_mode") {
    return first_option(intent.symbology);
  }
  if (id == "primitive.barcode.symbol_version") {
    return second_option(intent.symbology);
  }
  const auto* property = barcode_property(id);
  return property ? property->label : std::string_view{};
}

bool barcode_property_visible(std::string_view id, const BarcodeIntent& intent) noexcept {
  const auto* type = barcode_symbology(intent.symbology);
  if (!type) {
    return id == "primitive.barcode.symbology" || id == "primitive.barcode.content";
  }
  const auto field = id.substr(std::string_view("primitive.barcode.").size());
  if (field == "background") {
    return intent.background_enabled;
  }
  const auto has = [&](unsigned capability) { return (type->capabilities & capability) != 0; };
  const int symbology = intent.symbology;
  const bool gs1_data = has(ZINT_CAP_GS1) && (implicit_gs1(symbology) || intent.input_mode == GS1_MODE);
  if (field == "encoding_mode") {
    return !first_option(symbology).empty();
  }
  if (field == "symbol_version") {
    return !second_option(symbology).empty();
  }
  if (field == "primary") {
    return has(ZINT_CAP_COMPOSITE) ||
        (symbology == BARCODE_MAXICODE && intent.encoding_mode >= -1 && intent.encoding_mode <= 3);
  }
  if (field == "show_text") {
    return has(ZINT_CAP_HRT);
  }
  if (field == "small_text" || field == "bold_text" || field == "text_gap") {
    return has(ZINT_CAP_HRT) && intent.show_text;
  }
  if (field == "guard_descent" || field == "guard_whitespace") {
    return has(ZINT_CAP_EANUPC);
  }
  if (field == "eci" || field == "segments") {
    return has(ZINT_CAP_ECI);
  }
  if (field == "gs1_parentheses" || field == "gs1_no_check") {
    return gs1_data;
  }
  if (field == "gs_separator") {
    return symbology == BARCODE_DATAMATRIX && gs1_data;
  }
  if (field == "dots") {
    return has(ZINT_CAP_DOTTY);
  }
  if (field == "dot_size") {
    return (has(ZINT_CAP_DOTTY) && intent.dots) || symbology == BARCODE_DOTCODE;
  }
  if (field == "height_per_row") {
    return one_of(symbology, {BARCODE_CODE16K, BARCODE_CODE49, BARCODE_PDF417, BARCODE_PDF417COMP,
        BARCODE_CODABLOCKF, BARCODE_DBAR_EXPSTK, BARCODE_MICROPDF417, BARCODE_HIBC_PDF,
        BARCODE_HIBC_MICPDF, BARCODE_HIBC_BLOCKF, BARCODE_DBAR_EXPSTK_CC});
  }
  if (field == "height") {
    return !has(ZINT_CAP_FIXED_RATIO);
  }
  if (field == "reader_initialization") {
    return has(ZINT_CAP_READER_INIT);
  }
  if (field == "full_multibyte") {
    return has(ZINT_CAP_FULL_MULTIBYTE);
  }
  if (field == "mask") {
    return has(ZINT_CAP_MASK);
  }
  if (field.starts_with("append_")) {
    return has(ZINT_CAP_STRUCTAPP);
  }
  if (field == "compliant_height") {
    return has(ZINT_CAP_COMPLIANT_HEIGHT);
  }
  if (field == "separator_height") {
    return has(ZINT_CAP_BINDABLE);
  }
  if (field == "rows") {
    return one_of(symbology, {BARCODE_PDF417, BARCODE_PDF417COMP, BARCODE_DBAR_EXPSTK,
        BARCODE_HIBC_PDF, BARCODE_DBAR_EXPSTK_CC});
  }
  if (field == "data_matrix_shape" || field == "iso144") {
    return one_of(symbology, {BARCODE_DATAMATRIX, BARCODE_HIBC_DM});
  }
  if (field == "ultra_compression") {
    return symbology == BARCODE_ULTRA;
  }
  if (field == "extra_escapes") {
    return one_of(symbology, {BARCODE_CODE128, BARCODE_CODE128AB});
  }
  if (field == "fast") {
    return one_of(symbology, {BARCODE_PDF417, BARCODE_PDF417COMP, BARCODE_DATAMATRIX,
        BARCODE_MICROPDF417, BARCODE_HIBC_DM, BARCODE_HIBC_PDF, BARCODE_HIBC_MICPDF});
  }
  return barcode_property(id) != nullptr;
}

}  // namespace vecto::core
