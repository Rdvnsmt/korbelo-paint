#pragma once

#include "MeshData.h"

#include <cstdint>
#include <vector>

namespace kp {

// Compresses an RGBA8 buffer into a valid PNG byte stream using zlib.
std::vector<uint8_t> encodePngRgba(int width, int height, const uint8_t* rgba, int compressionLevel = 3);

// Exports a valid glTF 2.0 binary (.GLB) with embedded baseColor, metallicRoughness, and optional normal/emissive textures.
std::vector<uint8_t> exportGlb(
    const PaintMesh& mesh,
    const std::vector<uint8_t>& compBaseColorRgba,
    const std::vector<uint8_t>& compMetalRoughRgba,
    int texW,
    int texH,
    const std::vector<uint8_t>* compNormalRgba = nullptr,
    const std::vector<uint8_t>* compEmissiveRgba = nullptr
);

// Exports mesh geometry & active UVs only (used for autosave model.glb).
std::vector<uint8_t> exportMeshOnlyGlb(const PaintMesh& mesh);

// channelKind: 0=BaseColor(RGBA), 1=Roughness(Gray), 2=Metallic(Gray), 3=MetallicRoughness(glTF packed), 4=Normal(RGB), 5=Emissive(RGB)
std::vector<uint8_t> exportChannelPng(
    const std::vector<uint8_t>& compBaseColorRgba,
    const std::vector<uint8_t>& compMetalRoughRgba,
    int texW,
    int texH,
    int channelKind,
    const std::vector<uint8_t>* compNormalRgba = nullptr,
    const std::vector<uint8_t>* compEmissiveRgba = nullptr
);

} // namespace kp
