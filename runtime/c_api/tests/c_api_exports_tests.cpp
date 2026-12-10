// GAME-070: the shared library exports exactly the functions vecto_runtime.h declares, and the
// C test calls every one of them.
//
//   vecto_runtime_c_api_exports_tests <vecto_runtime.h> <c_api_c_tests.c>
//
// On Windows the export table of the loaded vecto_runtime DLL is read and compared as a set.
// Elsewhere every declared function must resolve (the linker's export list keeps everything
// else local; comparing the full table there is not implemented).

#include "vecto_runtime.h"

#include "../../tests/check.hpp"

#include <regex>
#include <set>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

std::set<std::string> declared_functions(const std::string& header) {
  std::set<std::string> names;
  const std::regex declaration(R"(VRT_API\s[^;]*?VRT_CALL\s+(vrt_\w+)\s*\()");
  for (auto it = std::sregex_iterator(header.begin(), header.end(), declaration); it != std::sregex_iterator(); ++it) {
    names.insert((*it)[1].str());
  }
  return names;
}

#if defined(_WIN32)
std::set<std::string> exported_functions() {
  std::set<std::string> names;
  // Any exported function locates the module.
  HMODULE module = nullptr;
  if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCSTR>(&vrt_library_version), &module)) {
    return names;
  }
  const auto* base = reinterpret_cast<const unsigned char*>(module);
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
  const IMAGE_DATA_DIRECTORY& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
  if (directory.VirtualAddress == 0) {
    return names;
  }
  const auto* exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + directory.VirtualAddress);
  const auto* name_table = reinterpret_cast<const DWORD*>(base + exports->AddressOfNames);
  for (DWORD index = 0; index < exports->NumberOfNames; ++index) {
    names.insert(reinterpret_cast<const char*>(base + name_table[index]));
  }
  return names;
}
#endif

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: vecto_runtime_c_api_exports_tests <vecto_runtime.h> <c_api_c_tests.c>\n");
    return 2;
  }
  // This call also keeps the library loaded: Ubuntu links with --as-needed, which drops a
  // shared library no code refers to, and then no name below resolves.
  VR_CHECK(vrt_library_version() == VRT_VERSION);

  const std::set<std::string> declared = declared_functions(vecto_runtime::test::read_text(argv[1]));
  VR_CHECK(declared.size() >= 79);
  std::printf("%zu functions declared\n", declared.size());

  const std::string c_test = vecto_runtime::test::read_text(argv[2]);
  for (const std::string& name : declared) {
    if (c_test.find(name + "(") == std::string::npos) {
      vecto_runtime::test::report_failure(__FILE__, __LINE__, name + " is not called by the C test");
    }
  }

#if defined(_WIN32)
  const std::set<std::string> exported = exported_functions();
  for (const std::string& name : declared) {
    if (exported.count(name) == 0) {
      vecto_runtime::test::report_failure(__FILE__, __LINE__, name + " is declared but not exported");
    }
  }
  for (const std::string& name : exported) {
    if (declared.count(name) == 0) {
      vecto_runtime::test::report_failure(__FILE__, __LINE__, name + " is exported but not declared");
    }
  }
#else
  for (const std::string& name : declared) {
    if (dlsym(RTLD_DEFAULT, name.c_str()) == nullptr) {
      vecto_runtime::test::report_failure(__FILE__, __LINE__, name + " does not resolve");
    }
  }
#endif
  return vecto_runtime::test::finish("vecto_runtime_c_api_exports_tests");
}
