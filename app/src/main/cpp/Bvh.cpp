#include "Bvh.h"

#include <algorithm>
#include <limits>

namespace kp {

void Bvh::clear() {
    mesh_ = nullptr;
    nodes_.clear();
    triIndices_.clear();
    triBounds_.clear();
    triCenters_.clear();
}

void Bvh::build(const PaintMesh& mesh) {
    clear();
    mesh_ = &mesh;
    const uint32_t triCount = static_cast<uint32_t>(mesh.triangleCount());
    if (triCount == 0) return;

    triIndices_.resize(triCount);
    triBounds_.resize(triCount);
    triCenters_.resize(triCount);
    for (uint32_t i = 0; i < triCount; ++i) {
        triIndices_[i] = i;
        uint32_t i0 = mesh.indices[i * 3 + 0];
        uint32_t i1 = mesh.indices[i * 3 + 1];
        uint32_t i2 = mesh.indices[i * 3 + 2];
        AABB b;
        b.expand(mesh.vertices[i0].pos);
        b.expand(mesh.vertices[i1].pos);
        b.expand(mesh.vertices[i2].pos);
        triBounds_[i] = b;
        triCenters_[i] = b.center();
    }

    nodes_.reserve(triCount * 2);
    buildRecursive(0, triCount);
}

int Bvh::buildRecursive(uint32_t start, uint32_t count) {
    Node node;
    for (uint32_t i = 0; i < count; ++i) {
        node.bounds.expand(triBounds_[triIndices_[start + i]]);
    }

    int idx = static_cast<int>(nodes_.size());
    nodes_.push_back(node);

    if (count <= 8) {
        nodes_[idx].firstTri = start;
        nodes_[idx].triCount = count;
        return idx;
    }

    Vec3 ext = node.bounds.size();
    int axis = 0;
    if (ext.y > ext.x && ext.y >= ext.z) axis = 1;
    else if (ext.z > ext.x && ext.z >= ext.y) axis = 2;

    uint32_t mid = start + count / 2;
    std::nth_element(
        triIndices_.begin() + start,
        triIndices_.begin() + mid,
        triIndices_.begin() + start + count,
        [&](uint32_t a, uint32_t b) {
            return triCenters_[a][axis] < triCenters_[b][axis];
        }
    );

    int left = buildRecursive(start, mid - start);
    int right = buildRecursive(mid, start + count - mid);
    nodes_[idx].left = left;
    nodes_[idx].right = right;
    return idx;
}

bool Bvh::raycast(const Ray& ray, HitResult& outHit) const {
    outHit = HitResult{};
    if (!mesh_ || nodes_.empty()) return false;
    Vec3 invDir{
        (std::fabs(ray.dir.x) > 1e-12f) ? (1.0f / ray.dir.x) : (ray.dir.x >= 0.0f ? 1e30f : -1e30f),
        (std::fabs(ray.dir.y) > 1e-12f) ? (1.0f / ray.dir.y) : (ray.dir.y >= 0.0f ? 1e30f : -1e30f),
        (std::fabs(ray.dir.z) > 1e-12f) ? (1.0f / ray.dir.z) : (ray.dir.z >= 0.0f ? 1e30f : -1e30f)
    };
    float bestT = std::numeric_limits<float>::max();
    float rootT = 0.0f;
    if (!rayIntersectsAABB(ray.origin, invDir, nodes_[0].bounds, bestT, rootT)) return false;
    raycastNode(0, ray, invDir, bestT, outHit);
    return outHit.hit;
}

void Bvh::raycastNode(int nodeIdx, const Ray& ray, const Vec3& invDir, float& bestT, HitResult& bestHit) const {
    const Node& n = nodes_[nodeIdx];

    if (n.triCount > 0) {
        for (uint32_t i = 0; i < n.triCount; ++i) {
            uint32_t ti = triIndices_[n.firstTri + i];
            const Vertex& v0 = mesh_->vertices[mesh_->indices[ti * 3 + 0]];
            const Vertex& v1 = mesh_->vertices[mesh_->indices[ti * 3 + 1]];
            const Vertex& v2 = mesh_->vertices[mesh_->indices[ti * 3 + 2]];
            float t = 0.0f, u = 0.0f, v = 0.0f;
            if (rayIntersectsTriangle(ray, v0.pos, v1.pos, v2.pos, t, u, v) && t < bestT) {
                bestT = t;
                float w0 = 1.0f - u - v;
                bestHit.hit = true;
                bestHit.triIndex = ti;
                bestHit.t = t;
                bestHit.w0 = w0;
                bestHit.w1 = u;
                bestHit.w2 = v;
                bestHit.pos = v0.pos * w0 + v1.pos * u + v2.pos * v;
                bestHit.normal = normalize(v0.normal * w0 + v1.normal * u + v2.normal * v);
                bestHit.uv = v0.uv * w0 + v1.uv * u + v2.uv * v;
            }
        }
        return;
    }

    float tLeft = std::numeric_limits<float>::max();
    float tRight = std::numeric_limits<float>::max();
    bool hitLeft = (n.left >= 0) && rayIntersectsAABB(ray.origin, invDir, nodes_[n.left].bounds, bestT, tLeft);
    bool hitRight = (n.right >= 0) && rayIntersectsAABB(ray.origin, invDir, nodes_[n.right].bounds, bestT, tRight);

    if (hitLeft && hitRight) {
        int nearIdx = (tLeft <= tRight) ? n.left : n.right;
        int farIdx = (tLeft <= tRight) ? n.right : n.left;
        float farT = (tLeft <= tRight) ? tRight : tLeft;
        raycastNode(nearIdx, ray, invDir, bestT, bestHit);
        if (farT < bestT) {
            raycastNode(farIdx, ray, invDir, bestT, bestHit);
        }
    } else if (hitLeft) {
        raycastNode(n.left, ray, invDir, bestT, bestHit);
    } else if (hitRight) {
        raycastNode(n.right, ray, invDir, bestT, bestHit);
    }
}

void Bvh::querySphere(const Vec3& center, float radius, std::vector<uint32_t>& outTriangles) const {
    outTriangles.clear();
    if (!mesh_ || nodes_.empty() || radius <= 0.0f) return;
    querySphereNode(0, center, radius, outTriangles);
}

void Bvh::querySphereNode(int nodeIdx, const Vec3& center, float radius, std::vector<uint32_t>& out) const {
    const Node& n = nodes_[nodeIdx];
    if (!n.bounds.intersectsSphere(center, radius)) return;
    if (n.triCount > 0) {
        for (uint32_t i = 0; i < n.triCount; ++i) {
            uint32_t ti = triIndices_[n.firstTri + i];
            if (triBounds_[ti].intersectsSphere(center, radius)) {
                out.push_back(ti);
            }
        }
        return;
    }
    if (n.left >= 0) querySphereNode(n.left, center, radius, out);
    if (n.right >= 0) querySphereNode(n.right, center, radius, out);
}

} // namespace kp
