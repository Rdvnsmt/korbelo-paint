#pragma once

#include "VecMath.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kp {

// Modular PBR channel enumeration (extensible for future Normal = 3, Height/Bump = 4).
enum class PbrChannel : uint8_t {
    BaseColor = 0,
    Roughness = 1,
    Metallic  = 2,
    // Normal = 3,
    // Height = 4,
};

struct Vertex {
    Vec3 pos{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv{0.0f, 0.0f};
    Vec2 oldUv{0.0f, 0.0f};
    Vec4 color{0.78f, 0.80f, 0.84f, 1.0f};
};

struct PaintMesh {
    std::string name = "Model";
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices; // triangles (multiple of 3)
    AABB bounds;
    bool hasUv = false;
    bool hasVertexColor = false;
    Vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    float roughnessFactor = 0.55f;
    float metallicFactor = 0.0f;
    Vec3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
    std::vector<uint8_t> embeddedBaseTexBytes;       // Raw PNG/JPEG bytes from GLB
    std::vector<uint8_t> embeddedMetalRoughTexBytes; // Raw PNG/JPEG bytes from GLB
    std::vector<uint8_t> embeddedNormalTexBytes;     // Raw PNG/JPEG bytes from GLB
    std::vector<uint8_t> embeddedEmissiveTexBytes;   // Raw PNG/JPEG bytes from GLB

    void computeBounds() {
        bounds = AABB{};
        for (const auto& v : vertices) {
            bounds.expand(v.pos);
        }
        if (!bounds.valid()) {
            bounds.min = {-1.0f, -1.0f, -1.0f};
            bounds.max = { 1.0f,  1.0f,  1.0f};
        }
    }

    size_t triangleCount() const { return indices.size() / 3; }

    void recomputeNormalsIfMissing(bool force = false) {
        if (vertices.empty() || indices.size() < 3) return;
        if (!force) {
            bool anyZero = false;
            for (const auto& v : vertices) {
                if (lengthSq(v.normal) < 1e-4f) { anyZero = true; break; }
            }
            if (!anyZero) return;
        }
        std::vector<Vec3> accum(vertices.size(), {0.0f, 0.0f, 0.0f});
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
            if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) continue;
            Vec3 n = cross(vertices[i1].pos - vertices[i0].pos, vertices[i2].pos - vertices[i0].pos);
            accum[i0] += n;
            accum[i1] += n;
            accum[i2] += n;
        }
        for (size_t i = 0; i < vertices.size(); ++i) {
            vertices[i].normal = lengthSq(accum[i]) > 1e-10f ? normalize(accum[i]) : Vec3{0.0f, 1.0f, 0.0f};
        }
    }
};

struct UvAnalysis {
    bool hasUv = false;
    bool hasVertexColor = false;
    bool hasBaseTexture = false;
    float degenerateRatio = 0.0f;
    float overlapRatio = 0.0f;
    bool outOfRange = false;
    bool recommendAutoUv = false;
    // 0 = OK, 1 = MissingUV, 2 = DegenerateOrPaletteAtlas, 3 = OverlappingUV, 4 = OutOfRangeUV
    int reasonCode = 0;
    int vertexCount = 0;
    int triangleCount = 0;
};

struct DirtyRect {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    bool valid = false;

    void expand(int x, int y, int maxW, int maxH) {
        x = std::clamp(x, 0, maxW - 1);
        y = std::clamp(y, 0, maxH - 1);
        if (!valid) {
            x0 = x1 = x;
            y0 = y1 = y;
            valid = true;
        } else {
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }

    void expandRect(const DirtyRect& o, int maxW, int maxH) {
        if (!o.valid) return;
        expand(o.x0, o.y0, maxW, maxH);
        expand(o.x1, o.y1, maxW, maxH);
    }

    void clear() { valid = false; }
    int width() const { return valid ? (x1 - x0 + 1) : 0; }
    int height() const { return valid ? (y1 - y0 + 1) : 0; }
};

} // namespace kp
