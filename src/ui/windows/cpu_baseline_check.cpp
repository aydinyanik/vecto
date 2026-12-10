// Startup check for the x86-64-v3 CPU baseline of the Windows clang-cl lanes
// (cmake/windows_clang_tuning.cmake). Every other translation unit may use AVX2, FMA,
// BMI and F16C instructions, so a CPU without them would otherwise crash with an
// illegal instruction before the user sees any message.
//
// This file is compiled for the plain x86-64 baseline and registers its check in the
// CRT's library initializer segment, which runs before the user-level static
// constructors of every other translation unit and before main().
#include <intrin.h>
#include <windows.h>

#include <cstdio>
#include <cwchar>

namespace {

bool cpuid_bit(int leaf, int subleaf, int register_index, int bit) {
  int registers[4] = {};
  __cpuidex(registers, leaf, subleaf);
  return (registers[register_index] & (1 << bit)) != 0;
}

bool cpu_meets_x86_64_v3() {
  int highest[4] = {};
  __cpuid(highest, 0);
  int highest_extended[4] = {};
  __cpuid(highest_extended, static_cast<int>(0x80000000u));
  if (highest[0] < 7 || static_cast<unsigned>(highest_extended[0]) < 0x80000001u) {
    return false;
  }
  constexpr int kEbx = 1;
  constexpr int kEcx = 2;
  // Leaf 1: FMA, MOVBE, OSXSAVE, AVX, F16C.
  const bool leaf1 = cpuid_bit(1, 0, kEcx, 12) && cpuid_bit(1, 0, kEcx, 22) &&
                     cpuid_bit(1, 0, kEcx, 27) && cpuid_bit(1, 0, kEcx, 28) &&
                     cpuid_bit(1, 0, kEcx, 29);
  if (!leaf1) {
    return false;
  }
  // The operating system must save the SSE and AVX register state.
  constexpr unsigned long long kSseAndAvxState = 0x6;
  if ((_xgetbv(0) & kSseAndAvxState) != kSseAndAvxState) {
    return false;
  }
  // Leaf 7: BMI1, AVX2, BMI2. Leaf 0x80000001: LZCNT.
  return cpuid_bit(7, 0, kEbx, 3) && cpuid_bit(7, 0, kEbx, 5) && cpuid_bit(7, 0, kEbx, 8) &&
         cpuid_bit(static_cast<int>(0x80000001u), 0, kEcx, 5);
}

void check_cpu_baseline() {
  if (cpu_meets_x86_64_v3()) {
    return;
  }
  const wchar_t* message =
      L"This build of Vecto requires a processor with AVX2 support (x86-64-v3: AVX2, FMA, "
      L"BMI1/2, F16C, MOVBE), as found in Intel and AMD processors from 2015 onward.\n\n"
      L"This processor does not provide it, so Vecto cannot start.";
  std::fputws(message, stderr);
  std::fputws(L"\n", stderr);
  if (GetConsoleWindow() == nullptr) {
    MessageBoxW(nullptr, message, L"Vecto: unsupported processor", MB_OK | MB_ICONERROR);
  }
  ExitProcess(1);
}

}  // namespace

// The CRT calls every function pointer in .CRT$XCL ("lib" initializers) before .CRT$XCU,
// where the compiler places ordinary static constructors.
#pragma section(".CRT$XCL", read)
extern "C" __declspec(allocate(".CRT$XCL")) void (*const vecto_cpu_baseline_check)() =
    check_cpu_baseline;
// Nothing references the pointer, so keep the linker from discarding it.
#pragma comment(linker, "/include:vecto_cpu_baseline_check")
