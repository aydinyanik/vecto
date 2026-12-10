#!/usr/bin/env python3
"""Apply the pinned Filament 1.71.5 external-image layout fix, idempotently."""
import argparse
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("source", type=Path)
a = parser.parse_args()
root = a.source / "filament/backend"
changes = [
    (root / "include/backend/platforms/VulkanPlatform.h",
     "            VkDeviceMemory stagingMemory = VK_NULL_HANDLE;",
     "            VkDeviceMemory stagingMemory = VK_NULL_HANDLE;\n"
     "            // Initial layout of a populated import; UNDEFINED keeps upstream behavior.\n"
     "            VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;"),
    (root / "src/vulkan/VulkanDriver.cpp",
     "\n    // Unlike uploaded textures or swapchains, we need to explicit transition this",
     "\n    // Preserve pixels supplied by the platform instead of discarding them.\n"
     "    auto const initialLayout = imgData.internal.valid() ? imgData.internal.initialLayout\n"
     "            : imgData.external.initialLayout;\n"
     "    VulkanLayout trackedLayout = VulkanLayout::UNDEFINED;\n"
     "    switch (initialLayout) {\n"
     "        case VK_IMAGE_LAYOUT_UNDEFINED: break;\n"
     "        case VK_IMAGE_LAYOUT_GENERAL: trackedLayout = VulkanLayout::STAGING; break;\n"
     "        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: trackedLayout = VulkanLayout::FRAG_READ; break;\n"
     "        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: trackedLayout = VulkanLayout::TRANSFER_DST; break;\n"
     "        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: trackedLayout = VulkanLayout::TRANSFER_SRC; break;\n"
     "        default: assert_invariant(false);\n"
     "    }\n"
     "    texture->setLayout(texture->getPrimaryViewRange(), trackedLayout);\n"
     "    // Unlike uploaded textures or swapchains, we need to explicit transition this"),
]
for path, old, new in changes:
    text = path.read_text()
    if new in text:
        continue
    if text.count(old) != 1:
        raise SystemExit(f"Unexpected pinned Filament source: {path}")
    path.write_text(text.replace(old, new))
print("Filament external-image layout patch applied")
