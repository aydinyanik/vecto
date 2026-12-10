#pragma once

#include "spectral_d3d12_resources.hpp"

namespace vecto::renderer::spectral {
struct Frame;
// Slot has been acquired (and reset), with retained public Skia texture infos.
// Records a closed native command list; does not submit or wait on the CPU.
[[nodiscard]] bool record_spectral_d3d12(D3D12SpectralState&, D3D12SpectralSlot&, const Frame&, bool bottom_up);
}
