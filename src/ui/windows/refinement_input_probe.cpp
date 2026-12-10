#include "refinement_input_probe.hpp"

#include "../../renderer/skia_refinement_yield.hpp"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace vecto::ui::windows {
namespace {

#if defined(_WIN32)
bool input_waiting() noexcept {
  // High word: the kinds of messages currently in the queue (low word: added since the last check).
  const auto queued = HIWORD(GetQueueStatus(QS_MOUSEBUTTON | QS_KEY | QS_MOUSEMOVE | QS_POINTER));
  if (queued & (QS_MOUSEBUTTON | QS_KEY)) return true;
  // A hover move is no reason to give up the Final picture; a move with a button held is a drag.
  if (!(queued & (QS_MOUSEMOVE | QS_POINTER))) return false;
  const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
  return held(VK_LBUTTON) || held(VK_RBUTTON) || held(VK_MBUTTON);
}

// Test only (tools/interaction_probe): posted mouse presses are not input to GetQueueStatus. This
// looks for them with PeekMessage, which can dispatch messages sent from other threads.
bool input_or_posted_press_waiting() noexcept {
  if (input_waiting()) return true;
  MSG message{};
  if (PeekMessageW(&message, nullptr, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_NOREMOVE) != 0) return true;
  // A posted drag move carries its held button in wParam.
  return PeekMessageW(&message, nullptr, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_NOREMOVE) != 0 &&
      (message.wParam & MK_LBUTTON) != 0;
}
#endif

}  // namespace

void install_refinement_input_probe() {
#if defined(_WIN32)
  wchar_t value[2]{};
  const bool posted = GetEnvironmentVariableW(L"VECTO_REFINEMENT_TEST_POSTED_INPUT", value, 2) == 1 && value[0] == L'1';
  renderer::set_refinement_input_probe(posted ? &input_or_posted_press_waiting : &input_waiting);
#endif
}

}  // namespace vecto::ui::windows
