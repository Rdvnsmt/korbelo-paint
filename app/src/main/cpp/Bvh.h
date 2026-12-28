#pragma once

#include "MeshData.h"
#include "VecMath.h"

#include <cstdint>
#include <vector>

namespace kp {

struct HitResult {
    bool hit = false;
    uint32_t triIndex = 0;
    float t = 0.0f;
    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    Vec3 pos{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv{0.0f, 0.0f};
};

class Bvh {
public:
    void build(const PaintMesh& mesh);
    void clear();
    bool raycast(const Ray& ray, HitResult& outHit) const;
    void querySphere(const Vec3& center, float radius, std::vector<uint32_t>& outTriangles) const;

private:
    struct Node {
        AABB bounds;
        int left = -1;
        int right = -1;
        uint32_t firstTri = 0;
        uint32_t triCount = 0;
    };

    const PaintMesh* mesh_ = nullptr;
    std::vector<Node> nodes_;
    std::vector<uint32_t> triIndices_;
    std::vector<AABB> triBounds_;
    std::vector<Vec3> triCenters_;

    int buildRecursive(uint32_t start, uint32_t count);
    void raycastNode(int nodeIdx, const Ray& ray, const Vec3& invDir, float& bestT, HitResult& bestHit) const;
    void querySphereNode(int nodeIdx, const Vec3& center, float radius, std::vector<uint32_t>& out) const;
};

} // namespace kp
