# Nayuki QR Code generator 1.8.0, framework-free C++ and MIT licensed.
include(FetchContent)
FetchContent_Declare(vecto_qrcodegen
  URL https://codeload.github.com/nayuki/QR-Code-generator/tar.gz/7ad95cedd8464a87f82221283612732ae4f3f305
  URL_HASH SHA256=4cc496832f58c531c1a322b92350559e9f64207116cfd3db541334fe86049735
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR vecto_library_only
)
FetchContent_MakeAvailable(vecto_qrcodegen)
add_library(vecto_qr_encoder STATIC "${vecto_qrcodegen_SOURCE_DIR}/cpp/qrcodegen.cpp")
target_include_directories(vecto_qr_encoder SYSTEM PUBLIC "${vecto_qrcodegen_SOURCE_DIR}/cpp")
target_compile_features(vecto_qr_encoder PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(vecto_qr_encoder PRIVATE /EHsc)
  set_property(TARGET vecto_qr_encoder PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
target_link_libraries(vecto_model PRIVATE vecto_qr_encoder)
install(FILES "${CMAKE_SOURCE_DIR}/licenses/Nayuki-QR-Code-MIT.txt" DESTINATION licenses)
