#pragma once

#include "MeshData.h"

#include <cstdint>
#include <vector>

namespace kp {

UvAnalysis analyzeUv(const PaintMesh& mesh);

// uvMode: 0 = Smart 6-Axis Box (boundary-smoothed charts), 1 = Cylindrical (hidden back seam + caps)
// Preserves original v.uv into v.oldUv before replacing v.uv.
void generateAutoUv(PaintMesh& mesh, int texResolution, int uvMode = 0);

// Bakes embedded texture (via oldUv), vertex color, or baseColorFactor into RGBA8 buffer.
void bakeBaseColorToBuffer(
    const PaintMesh& mesh,
    int width,
    int height,
    const uint8_t* oldTexRgba,
    int oldTexW,
    int oldTexH,
    std::vector<uint8_t>& outBaseColorRgba
);

// Bakes/resamples any PBR RGBA8 texture (BaseColor, MetallicRoughness, Normal, Emissive).
// When useAutoUv is false, directly resamples srcRgba to preserve existing UV layout & gutter dilation.
void bakeTextureToBuffer(
    const PaintMesh& mesh,
    bool useAutoUv,
    int width,
    int height,
    const uint8_t* srcRgba,
    int srcW,
    int srcH,
    float scaleR, float scaleG, float scaleB,
    uint8_t defaultR, uint8_t defaultG, uint8_t defaultB,
    bool isNormalMap,
    float normalScale,
    std::vector<uint8_t>& outRgba
);

} // namespace kp
