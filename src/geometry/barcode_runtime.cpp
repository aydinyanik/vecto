#include "barcode_runtime.hpp"
#include "vecto/core/barcode_options.hpp"

#include <zint.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace vecto::core {
namespace {
std::filesystem::path bundled_library() {
  std::filesystem::path executable;
#ifdef _WIN32
  std::wstring buffer(32768, L'\0');
  const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length && length < buffer.size()) {
    buffer.resize(length);
    executable = buffer;
  }
#elif defined(__APPLE__)
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> buffer(size);
  if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
    executable = buffer.data();
  }
#else
  std::error_code error;
  executable = std::filesystem::read_symlink("/proc/self/exe", error);
#endif
  if (!executable.empty()) {
    const auto adjacent = executable.parent_path() / VECTO_ZINT_FILENAME;
    std::error_code error;
    if (executable.stem() == "Vecto" || executable.stem() == "vecto" ||
        std::filesystem::is_regular_file(adjacent, error)) {
      return adjacent;
    }
  }
  // Standalone model tests and development tools use the same pinned build. The path is
  // absolute or relative to the build folder, which holds these executables.
  return executable.parent_path() / VECTO_ZINT_LIBRARY;
}
}

struct BarcodeRuntime::Impl final {
#ifdef _WIN32
  HMODULE library{};
#else
  void* library{};
#endif
  decltype(&ZBarcode_Create) create{};
  decltype(&ZBarcode_Delete) destroy{};
  decltype(&ZBarcode_Encode_Segs_and_Buffer_Vector) encode{};
  decltype(&ZBarcode_Encode_Segs) encode_only{};

  template<class Function>
  Function resolve(const char* name) {
#ifdef _WIN32
    const auto address = GetProcAddress(library, name);
#else
    const auto address = dlsym(library, name);
#endif
    if (!address) {
      throw std::runtime_error(std::string("The bundled Zint library is missing ") + name + ". Repair the Vecto installation.");
    }
    return reinterpret_cast<Function>(address);
  }

  ~Impl() {
    if (!library) {
      return;
    }
#ifdef _WIN32
    FreeLibrary(library);
#else
    dlclose(library);
#endif
  }
};

BarcodeRuntime::BarcodeRuntime(const std::filesystem::path& library)
    : impl_(std::make_unique<Impl>()) {
  const auto path = library.empty() ? bundled_library() : library;
#ifdef _WIN32
  impl_->library = LoadLibraryExW(path.c_str(), nullptr,
      LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
#else
  impl_->library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
  if (!impl_->library) {
    throw std::runtime_error("The bundled Zint barcode library is unavailable. Repair the Vecto installation.");
  }
  const auto version = impl_->resolve<decltype(&ZBarcode_Version)>("ZBarcode_Version");
  if (version() != 21600) {
    throw std::runtime_error("The bundled Zint library does not match version 2.16.0. Repair the Vecto installation.");
  }
  impl_->create = impl_->resolve<decltype(&ZBarcode_Create)>("ZBarcode_Create");
  impl_->destroy = impl_->resolve<decltype(&ZBarcode_Delete)>("ZBarcode_Delete");
  impl_->encode_only = impl_->resolve<decltype(&ZBarcode_Encode_Segs)>("ZBarcode_Encode_Segs");
  impl_->encode = impl_->resolve<decltype(&ZBarcode_Encode_Segs_and_Buffer_Vector)>(
      "ZBarcode_Encode_Segs_and_Buffer_Vector");
}

BarcodeRuntime::~BarcodeRuntime() = default;

std::shared_ptr<BarcodeRuntime> BarcodeRuntime::acquire() {
  static std::mutex mutex;
  static std::weak_ptr<BarcodeRuntime> loaded;
  static std::string failure;
  static std::chrono::steady_clock::time_point failed_at;
  // A missing or mismatched library does not appear mid-session. Retrying the
  // loader on every evaluation or bounds query would only repeat the failure.
  constexpr auto retry_after = std::chrono::seconds(5);
  const std::lock_guard lock(mutex);
  auto runtime = loaded.lock();
  if (runtime) {
    return runtime;
  }
  const auto now = std::chrono::steady_clock::now();
  if (!failure.empty() && now - failed_at < retry_after) {
    throw std::runtime_error(failure);
  }
  try {
    runtime = std::make_shared<BarcodeRuntime>();
  } catch (const std::exception& error) {
    failure = error.what();
    failed_at = now;
    throw;
  }
  failure.clear();
  loaded = runtime;
  return runtime;
}

BarcodeRuntime::Symbol::Symbol(BarcodeRuntime& runtime, const BarcodeIntent& authored, bool vector_output)
    : runtime_(runtime) {
  if (!valid_barcode_intent(authored)) {
    throw std::runtime_error("Invalid Barcode property value");
  }
  // Only settings the current symbology uses reach the encoder.
  const auto intent = barcode_encoder_intent(authored);
  if (intent.primary.size() >= sizeof(zint_symbol::primary) || intent.append_id.size() > sizeof(zint_structapp::id)) {
    throw std::runtime_error("Barcode primary message or structured-append ID exceeds the encoder capacity");
  }
  // Construct all potentially allocating input before taking ownership of a symbol.
  std::vector<zint_seg> segments;
  segments.reserve(intent.segments.size() + 1);
  segments.push_back({reinterpret_cast<unsigned char*>(const_cast<char*>(intent.content.data())),
      static_cast<int>(intent.content.size()), intent.eci});
  for (const auto& segment : intent.segments) {
    segments.push_back({reinterpret_cast<unsigned char*>(const_cast<char*>(segment.text.data())),
        static_cast<int>(segment.text.size()), segment.eci});
  }
  symbol_ = runtime_.impl_->create();
  if (!symbol_) {
    throw std::bad_alloc();
  }
  try {
    symbol_->symbology = intent.symbology;
    symbol_->height = static_cast<float>(intent.height);
    // Vector output normally doubles X dimensions at scale 1. Keep adapter input
    // in modules, then apply the authored document-unit module size once.
    symbol_->scale = 0.5f;
    symbol_->whitespace_width = intent.whitespace_width;
    symbol_->whitespace_height = intent.whitespace_height;
    symbol_->border_width = intent.border_width;
    symbol_->option_1 = intent.encoding_mode;
    symbol_->option_2 = intent.symbol_version;
    if (intent.symbology == BARCODE_DATAMATRIX || intent.symbology == BARCODE_HIBC_DM ||
        intent.symbology == BARCODE_MAILMARK_2D) {
      symbol_->option_3 = intent.data_matrix_shape == 1 ? DM_SQUARE
          : intent.data_matrix_shape == 2 ? DM_DMRE : 0;
      if (intent.iso144) {
        symbol_->option_3 |= DM_ISO_144;
      }
    } else if (intent.symbology == BARCODE_ULTRA) {
      symbol_->option_3 = intent.ultra_compression ? ULTRA_COMPRESSION : 0;
    } else if (intent.symbology == BARCODE_PDF417 || intent.symbology == BARCODE_PDF417COMP ||
               intent.symbology == BARCODE_HIBC_PDF || intent.symbology == BARCODE_DBAR_EXPSTK ||
               intent.symbology == BARCODE_DBAR_EXPSTK_CC) {
      symbol_->option_3 = intent.rows;
    } else {
      const auto* type = barcode_symbology(intent.symbology);
      if (type && (type->capabilities & ZINT_CAP_FULL_MULTIBYTE) && intent.full_multibyte) {
        symbol_->option_3 = ZINT_FULL_MULTIBYTE;
      }
      if (type && (type->capabilities & ZINT_CAP_MASK) && intent.mask >= 0) {
        symbol_->option_3 |= (intent.mask + 1) << 8;
      }
      if (type && (type->capabilities & ZINT_CAP_BINDABLE)) {
        symbol_->option_3 = intent.separator_height;
      }
    }
    symbol_->input_mode = intent.input_mode;
    if (intent.extra_escapes) {
      symbol_->input_mode |= EXTRA_ESCAPE_MODE;
    }
    if (intent.height_per_row) {
      symbol_->input_mode |= HEIGHTPERROW_MODE;
    }
    if (intent.gs_separator) {
      symbol_->output_options |= GS1_GS_SEPARATOR;
    }
    if (intent.escapes) {
      symbol_->input_mode |= ESCAPE_MODE;
    }
    if (intent.gs1_parentheses) {
      symbol_->input_mode |= GS1PARENS_MODE;
    }
    if (intent.gs1_no_check) {
      symbol_->input_mode |= GS1NOCHECK_MODE;
    }
    if (intent.fast) {
      symbol_->input_mode |= FAST_MODE;
    }
    symbol_->eci = intent.eci;
    symbol_->show_hrt = intent.show_text;
    symbol_->text_gap = static_cast<float>(intent.text_gap);
    symbol_->guard_descent = static_cast<float>(intent.guard_descent);
    symbol_->dot_size = static_cast<float>(intent.dot_size);
    if (intent.reader_initialization) {
      symbol_->output_options |= READER_INIT;
    }
    if (intent.compliant_height) {
      symbol_->output_options |= COMPLIANT_HEIGHT;
    }
    if (intent.small_text) {
      symbol_->output_options |= SMALL_TEXT;
    }
    if (intent.bold_text) {
      symbol_->output_options |= BOLD_TEXT;
    }
    if (intent.dots) {
      symbol_->output_options |= BARCODE_DOTTY_MODE;
    }
    if (intent.guard_whitespace) {
      symbol_->output_options |= EANUPC_GUARD_WHITESPACE;
    }
    if (intent.quiet_zones == 1) {
      symbol_->output_options |= BARCODE_QUIET_ZONES;
    }
    if (intent.quiet_zones == 2) {
      symbol_->output_options |= BARCODE_NO_QUIET_ZONES;
    }
    if (intent.border == 1) {
      symbol_->output_options |= BARCODE_BOX;
    }
    if (intent.border == 2) {
      symbol_->output_options |= BARCODE_BIND;
    }
    if (intent.border == 3) {
      symbol_->output_options |= BARCODE_BIND_TOP;
    }
    std::copy(intent.primary.begin(), intent.primary.end(), symbol_->primary);
    symbol_->structapp.count = intent.append_count;
    symbol_->structapp.index = intent.append_index;
    std::copy(intent.append_id.begin(), intent.append_id.end(), symbol_->structapp.id);
    const int status = vector_output
        ? runtime_.impl_->encode(symbol_, segments.data(), static_cast<int>(segments.size()), 0)
        : runtime_.impl_->encode_only(symbol_, segments.data(), static_cast<int>(segments.size()));
    failed_ = status >= ZINT_ERROR;
    if (status) {
      diagnostic_ = symbol_->errtxt;
    }
  } catch (...) {
    runtime_.impl_->destroy(symbol_);
    symbol_ = nullptr;
    throw;
  }
}

BarcodeRuntime::Symbol::~Symbol() {
  runtime_.impl_->destroy(symbol_);
}

}  // namespace vecto::core
