#include "SmartUV.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>

namespace kp {

namespace {

inline float triArea2D(const Vec2& a, const Vec2& b, const Vec2& c) {
    return 0.5f * std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
}

inline Vec3 triFaceNormal(const PaintMesh& m, uint32_t ti) {
    const Vec3& p0 = m.vertices[m.indices[ti * 3 + 0]].pos;
    const Vec3& p1 = m.vertices[m.indices[ti * 3 + 1]].pos;
    const Vec3& p2 = m.vertices[m.indices[ti * 3 + 2]].pos;
    Vec3 n = cross(p1 - p0, p2 - p0);
    return lengthSq(n) > 1e-12f ? normalize(n) : Vec3{0.0f, 1.0f, 0.0f};
}

inline uint64_t packEdgeKey(uint32_t a, uint32_t b) {
    if (a > b) std::swap(a, b);
    return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
}

struct Chart {
    std::vector<uint32_t> tris;
    Vec3 avgNormal{0.0f, 1.0f, 0.0f};
    Vec3 tangent{1.0f, 0.0f, 0.0f};
    Vec3 bitangent{0.0f, 0.0f, 1.0f};
    float minU = 0.0f, minV = 0.0f;
    float maxU = 0.0f, maxV = 0.0f;
    float width = 0.0f, height = 0.0f;
    float placedX = 0.0f, placedY = 0.0f;
};

bool tryPackCharts(
    std::vector<Chart>& charts,
    const std::vector<size_t>& order,
    float scale,
    float gutterNorm
) {
    float curX = gutterNorm;
    float curY = gutterNorm;
    float rowH = 0.0f;
    for (size_t idx : order) {
        Chart& c = charts[idx];
        float w = std::max(c.width * scale, 1e-4f);
        float h = std::max(c.height * scale, 1e-4f);
        if (w + gutterNorm * 2.0f > 1.0f || h + gutterNorm * 2.0f > 1.0f) {
            return false;
        }
        if (curX + w + gutterNorm > 1.0f) {
            curX = gutterNorm;
            curY += rowH + gutterNorm;
            rowH = 0.0f;
        }
        if (curY + h + gutterNorm > 1.0f) {
            return false;
        }
        c.placedX = curX;
        c.placedY = curY;
        curX += w + gutterNorm;
        rowH = std::max(rowH, h);
    }
    return true;
}

void computeBarycentric2D(
    float px, float py,
    const Vec2& a, const Vec2& b, const Vec2& c,
    float& w0, float& w1, float& w2
) {
    float denom = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::fabs(denom) < 1e-10f) {
        w0 = w1 = w2 = -1.0f;
        return;
    }
    float inv = 1.0f / denom;
    w0 = ((b.y - c.y) * (px - c.x) + (c.x - b.x) * (py - c.y)) * inv;
    w1 = ((c.y - a.y) * (px - c.x) + (a.x - c.x) * (py - c.y)) * inv;
    w2 = 1.0f - w0 - w1;
}

} // namespace

UvAnalysis analyzeUv(const PaintMesh& mesh) {
    UvAnalysis res;
    res.hasUv = mesh.hasUv;
    res.hasVertexColor = mesh.hasVertexColor;
    res.hasBaseTexture = !mesh.embeddedBaseTexBytes.empty() ||
                         !mesh.embeddedMetalRoughTexBytes.empty() ||
                         !mesh.embeddedNormalTexBytes.empty() ||
                         !mesh.embeddedEmissiveTexBytes.empty();
    res.vertexCount = static_cast<int>(mesh.vertices.size());
    res.triangleCount = static_cast<int>(mesh.triangleCount());

    if (!mesh.hasUv || res.triangleCount == 0) {
        res.recommendAutoUv = true;
        res.reasonCode = 1; // MissingUV
        return res;
    }

    int degenerateCount = 0;
    int outOfRangeCount = 0;
    const size_t triCount = mesh.triangleCount();

    constexpr int kGrid = 256;
    std::vector<uint8_t> grid(kGrid * kGrid, 0);
    int coveredCells = 0;
    int overlappedCells = 0;

    for (size_t ti = 0; ti < triCount; ++ti) {
        const Vec2& uv0 = mesh.vertices[mesh.indices[ti * 3 + 0]].uv;
        const Vec2& uv1 = mesh.vertices[mesh.indices[ti * 3 + 1]].uv;
        const Vec2& uv2 = mesh.vertices[mesh.indices[ti * 3 + 2]].uv;

        float area = triArea2D(uv0, uv1, uv2);
        if (area < 1e-7f) {
            ++degenerateCount;
            continue;
        }

        if (uv0.x < -0.02f || uv0.x > 1.02f || uv0.y < -0.02f || uv0.y > 1.02f ||
            uv1.x < -0.02f || uv1.x > 1.02f || uv1.y < -0.02f || uv1.y > 1.02f ||
            uv2.x < -0.02f || uv2.x > 1.02f || uv2.y < -0.02f || uv2.y > 1.02f) {
            ++outOfRangeCount;
        }

        // Rasterize triangle center / bbox into occupancy grid (cap bbox work for huge UVs)
        float minU = std::clamp(std::min({uv0.x, uv1.x, uv2.x}), 0.0f, 1.0f);
        float maxU = std::clamp(std::max({uv0.x, uv1.x, uv2.x}), 0.0f, 1.0f);
        float minV = std::clamp(std::min({uv0.y, uv1.y, uv2.y}), 0.0f, 1.0f);
        float maxV = std::clamp(std::max({uv0.y, uv1.y, uv2.y}), 0.0f, 1.0f);

        int x0 = std::clamp(static_cast<int>(minU * (kGrid - 1)), 0, kGrid - 1);
        int x1 = std::clamp(static_cast<int>(maxU * (kGrid - 1)), 0, kGrid - 1);
        int y0 = std::clamp(static_cast<int>(minV * (kGrid - 1)), 0, kGrid - 1);
        int y1 = std::clamp(static_cast<int>(maxV * (kGrid - 1)), 0, kGrid - 1);

        // Mark interior cell samples to avoid false positives on shared edges
        for (int y = y0; y <= y1; ++y) {
            float py = (y + 0.5f) / static_cast<float>(kGrid);
            for (int x = x0; x <= x1; ++x) {
                float px = (x + 0.5f) / static_cast<float>(kGrid);
                float w0, w1, w2;
                computeBarycentric2D(px, py, uv0, uv1, uv2, w0, w1, w2);
                if (w0 > 0.02f && w1 > 0.02f && w2 > 0.02f) {
                    size_t cell = static_cast<size_t>(y * kGrid + x);
                    if (grid[cell] == 0) {
                        grid[cell] = 1;
                        ++coveredCells;
                    } else if (grid[cell] == 1) {
                        grid[cell] = 2;
                        ++overlappedCells;
                    }
                }
            }
        }
    }

    res.degenerateRatio = static_cast<float>(degenerateCount) / static_cast<float>(triCount);
    res.overlapRatio = coveredCells > 0 ? (static_cast<float>(overlappedCells) / static_cast<float>(coveredCells)) : 0.0f;
    res.outOfRange = (static_cast<float>(outOfRangeCount) / static_cast<float>(triCount)) > 0.05f;

    if (res.degenerateRatio > 0.15f) {
        res.recommendAutoUv = true;
        res.reasonCode = 2; // DegenerateOrPaletteAtlas
    } else if (res.overlapRatio > 0.10f) {
        res.recommendAutoUv = true;
        res.reasonCode = 3; // OverlappingUV
    } else if (res.outOfRange) {
        res.recommendAutoUv = true;
        res.reasonCode = 4; // OutOfRangeUV
    } else {
        res.recommendAutoUv = false;
        res.reasonCode = 0;
    }

    return res;
}

void generateAutoUv(PaintMesh& mesh, int texResolution, int uvMode) {
    const uint32_t triCount = static_cast<uint32_t>(mesh.triangleCount());
    if (triCount == 0 || mesh.vertices.empty()) return;

    // Save old UVs for color baking
    for (auto& v : mesh.vertices) {
        v.oldUv = v.uv;
    }

    // Mode 1: Cylindrical unwrap (single hidden back seam at -Z, clean top/bottom caps)
    if (uvMode == 1) {
        const Vec3 center = mesh.bounds.center();
        const float minY = mesh.bounds.min.y;
        const float maxY = mesh.bounds.max.y;
        const float heightSpan = std::max(maxY - minY, 1e-4f);

        std::vector<uint32_t> bodyTris, topTris, botTris;
        bodyTris.reserve(triCount);
        for (uint32_t ti = 0; ti < triCount; ++ti) {
            Vec3 fn = triFaceNormal(mesh, ti);
            if (fn.y > 0.85f) topTris.push_back(ti);
            else if (fn.y < -0.85f) botTris.push_back(ti);
            else bodyTris.push_back(ti);
        }

        const bool hasCaps = (!topTris.empty() || !botTris.empty());
        const float pad = (texResolution >= 2048 ? 14.0f : 8.0f) / static_cast<float>(std::max(texResolution, 256));
        const float bodyVMax = hasCaps ? 0.72f : (1.0f - pad);

        std::vector<Vertex> newVerts;
        std::vector<uint32_t> newIndices;
        newVerts.reserve(mesh.vertices.size() + triCount / 4);
        newIndices.reserve(mesh.indices.size());

        // Body strip with seam-wrap fix so no triangle stretches across u=0/1
        for (uint32_t ti : bodyTris) {
            float us[3], vs[3];
            uint32_t vis[3];
            for (int k = 0; k < 3; ++k) {
                vis[k] = mesh.indices[ti * 3 + k];
                const Vec3& p = mesh.vertices[vis[k]].pos;
                float u = (std::atan2(p.x - center.x, p.z - center.z) + kPi) / (2.0f * kPi);
                float v = (p.y - minY) / heightSpan;
                us[k] = clampf(u, 0.0f, 1.0f);
                vs[k] = clampf(v, 0.0f, 1.0f);
            }
            float minU = std::min({us[0], us[1], us[2]});
            float maxU = std::max({us[0], us[1], us[2]});
            if (maxU - minU > 0.5f) {
                for (int k = 0; k < 3; ++k) {
                    if (us[k] < 0.5f) us[k] += 1.0f;
                }
            }
            for (int k = 0; k < 3; ++k) {
                Vertex v = mesh.vertices[vis[k]];
                float uNorm = std::min(us[k], 1.0f);
                v.uv.x = pad + uNorm * (1.0f - 2.0f * pad);
                v.uv.y = pad + vs[k] * (bodyVMax - pad);
                newIndices.push_back(static_cast<uint32_t>(newVerts.size()));
                newVerts.push_back(v);
            }
        }

        auto appendCap = [&](const std::vector<uint32_t>& capTris, float u0, float u1, float v0, float v1) {
            if (capTris.empty()) return;
            float minX = std::numeric_limits<float>::max(), maxX = -std::numeric_limits<float>::max();
            float minZ = std::numeric_limits<float>::max(), maxZ = -std::numeric_limits<float>::max();
            for (uint32_t ti : capTris) {
                for (int k = 0; k < 3; ++k) {
                    const Vec3& p = mesh.vertices[mesh.indices[ti * 3 + k]].pos;
                    minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
                    minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z);
                }
            }
            float span = std::max({maxX - minX, maxZ - minZ, 1e-4f});
            float cx = 0.5f * (minX + maxX);
            float cz = 0.5f * (minZ + maxZ);
            for (uint32_t ti : capTris) {
                for (int k = 0; k < 3; ++k) {
                    Vertex v = mesh.vertices[mesh.indices[ti * 3 + k]];
                    float nx = (v.pos.x - cx) / span + 0.5f;
                    float nz = (v.pos.z - cz) / span + 0.5f;
                    v.uv.x = u0 + clampf(nx, 0.0f, 1.0f) * (u1 - u0);
                    v.uv.y = v0 + clampf(nz, 0.0f, 1.0f) * (v1 - v0);
                    newIndices.push_back(static_cast<uint32_t>(newVerts.size()));
                    newVerts.push_back(v);
                }
            }
        };

        appendCap(topTris, 0.04f, 0.46f, 0.76f, 0.96f);
        appendCap(botTris, 0.54f, 0.96f, 0.76f, 0.96f);

        mesh.vertices = std::move(newVerts);
        mesh.indices = std::move(newIndices);
        mesh.hasUv = true;
        return;
    }

    // Mode 0: Straightened 6-Axis Smart Box UV
    // Build edge-based triangle adjacency
    std::vector<Vec3> faceNormals(triCount);
    std::unordered_map<uint64_t, std::vector<uint32_t>> edgeMap;
    edgeMap.reserve(triCount * 2);

    auto quantPos = [](const Vec3& p) -> uint64_t {
        int32_t ix = static_cast<int32_t>(std::round(p.x * 10000.0f));
        int32_t iy = static_cast<int32_t>(std::round(p.y * 10000.0f));
        int32_t iz = static_cast<int32_t>(std::round(p.z * 10000.0f));
        uint64_t hx = static_cast<uint64_t>(ix & 0x1FFFFF);
        uint64_t hy = static_cast<uint64_t>(iy & 0x1FFFFF);
        uint64_t hz = static_cast<uint64_t>(iz & 0x1FFFFF);
        return (hx << 42) | (hy << 21) | hz;
    };

    std::unordered_map<uint64_t, uint32_t> posToCanon;
    std::vector<uint32_t> canonVert(mesh.vertices.size());
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        uint64_t k = quantPos(mesh.vertices[i].pos);
        auto it = posToCanon.find(k);
        if (it == posToCanon.end()) {
            uint32_t id = static_cast<uint32_t>(posToCanon.size());
            posToCanon[k] = id;
            canonVert[i] = id;
        } else {
            canonVert[i] = it->second;
        }
    }

    for (uint32_t ti = 0; ti < triCount; ++ti) {
        faceNormals[ti] = triFaceNormal(mesh, ti);
        uint32_t c0 = canonVert[mesh.indices[ti * 3 + 0]];
        uint32_t c1 = canonVert[mesh.indices[ti * 3 + 1]];
        uint32_t c2 = canonVert[mesh.indices[ti * 3 + 2]];
        edgeMap[packEdgeKey(c0, c1)].push_back(ti);
        edgeMap[packEdgeKey(c1, c2)].push_back(ti);
        edgeMap[packEdgeKey(c2, c0)].push_back(ti);
    }

    static const Vec3 kAxes[6] = {
        { 1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f},
        { 0.0f, 1.0f, 0.0f}, { 0.0f,-1.0f, 0.0f},
        { 0.0f, 0.0f, 1.0f}, { 0.0f, 0.0f,-1.0f}
    };

    std::vector<int> triAxis(triCount, 0);
    for (uint32_t ti = 0; ti < triCount; ++ti) {
        const Vec3& fn = faceNormals[ti];
        int bestA = 0;
        float bestD = dot(fn, kAxes[0]);
        for (int a = 1; a < 6; ++a) {
            float d = dot(fn, kAxes[a]);
            if (d > bestD) { bestD = d; bestA = a; }
        }
        triAxis[ti] = bestA;
    }

    // Majority-neighbor smoothing (2 passes) to straighten island seams
    std::vector<int> nextAxis(triCount);
    for (int pass = 0; pass < 2; ++pass) {
        nextAxis = triAxis;
        for (uint32_t ti = 0; ti < triCount; ++ti) {
            int counts[6] = {0, 0, 0, 0, 0, 0};
            uint32_t c[3] = {
                canonVert[mesh.indices[ti * 3 + 0]],
                canonVert[mesh.indices[ti * 3 + 1]],
                canonVert[mesh.indices[ti * 3 + 2]]
            };
            for (int e = 0; e < 3; ++e) {
                auto it = edgeMap.find(packEdgeKey(c[e], c[(e + 1) % 3]));
                if (it == edgeMap.end()) continue;
                for (uint32_t nb : it->second) {
                    if (nb != ti) counts[triAxis[nb]]++;
                }
            }
            int curA = triAxis[ti];
            int bestA = curA;
            int bestC = counts[curA];
            for (int a = 0; a < 6; ++a) {
                if (counts[a] > bestC && dot(faceNormals[ti], kAxes[a]) > 0.25f) {
                    bestC = counts[a];
                    bestA = a;
                }
            }
            nextAxis[ti] = bestA;
        }
        triAxis.swap(nextAxis);
    }

    // Group connected components sharing the same smoothed projection axis
    std::vector<uint8_t> visited(triCount, 0);
    std::vector<Chart> charts;
    for (uint32_t startTri = 0; startTri < triCount; ++startTri) {
        if (visited[startTri]) continue;
        visited[startTri] = 1;
        int axis = triAxis[startTri];

        Chart chart;
        chart.avgNormal = kAxes[axis];
        Vec3 upRef = (std::fabs(chart.avgNormal.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        chart.tangent = normalize(cross(upRef, chart.avgNormal));
        chart.bitangent = normalize(cross(chart.avgNormal, chart.tangent));

        std::queue<uint32_t> q;
        q.push(startTri);
        while (!q.empty()) {
            uint32_t cur = q.front();
            q.pop();
            chart.tris.push_back(cur);

            uint32_t c[3] = {
                canonVert[mesh.indices[cur * 3 + 0]],
                canonVert[mesh.indices[cur * 3 + 1]],
                canonVert[mesh.indices[cur * 3 + 2]]
            };
            for (int e = 0; e < 3; ++e) {
                auto it = edgeMap.find(packEdgeKey(c[e], c[(e + 1) % 3]));
                if (it == edgeMap.end()) continue;
                for (uint32_t nb : it->second) {
                    if (!visited[nb] && triAxis[nb] == axis) {
                        visited[nb] = 1;
                        q.push(nb);
                    }
                }
            }
        }

        float minU = std::numeric_limits<float>::max();
        float minV = std::numeric_limits<float>::max();
        float maxU = -std::numeric_limits<float>::max();
        float maxV = -std::numeric_limits<float>::max();
        for (uint32_t ti : chart.tris) {
            for (int k = 0; k < 3; ++k) {
                const Vec3& p = mesh.vertices[mesh.indices[ti * 3 + k]].pos;
                float u = dot(p, chart.tangent);
                float v = dot(p, chart.bitangent);
                minU = std::min(minU, u);
                maxU = std::max(maxU, u);
                minV = std::min(minV, v);
                maxV = std::max(maxV, v);
            }
        }
        chart.minU = minU;
        chart.minV = minV;
        chart.maxU = maxU;
        chart.maxV = maxV;
        chart.width = std::max(maxU - minU, 1e-4f);
        chart.height = std::max(maxV - minV, 1e-4f);
        charts.push_back(std::move(chart));
    }

    // Sort charts tallest first for shelf packing
    std::vector<size_t> order(charts.size());
    for (size_t i = 0; i < charts.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return charts[a].height > charts[b].height;
    });

    const float gutterPx = (texResolution >= 2048) ? 12.0f : 6.0f;
    const float gutterNorm = gutterPx / static_cast<float>(std::max(texResolution, 256));

    float totalChartArea = 0.0f;
    float maxDim = 1e-4f;
    for (const auto& c : charts) {
        totalChartArea += c.width * c.height;
        maxDim = std::max(maxDim, std::max(c.width, c.height));
    }

    float hi = std::min(0.95f / maxDim, 1.5f / std::sqrt(std::max(totalChartArea, 1e-6f)));
    float lo = hi * 0.01f;
    float bestScale = lo;

    for (int iter = 0; iter < 24; ++iter) {
        float mid = 0.5f * (lo + hi);
        if (tryPackCharts(charts, order, mid, gutterNorm)) {
            bestScale = mid;
            lo = mid;
        } else {
            hi = mid;
        }
    }
    tryPackCharts(charts, order, bestScale, gutterNorm);

    // Rebuild mesh vertices split per chart so seams never share UV coordinates
    std::vector<Vertex> newVerts;
    std::vector<uint32_t> newIndices;
    newIndices.reserve(mesh.indices.size());
    newVerts.reserve(mesh.vertices.size() + charts.size() * 8);

    for (const auto& c : charts) {
        std::unordered_map<uint32_t, uint32_t> localMap;
        for (uint32_t ti : c.tris) {
            for (int k = 0; k < 3; ++k) {
                uint32_t oldVi = mesh.indices[ti * 3 + k];
                auto it = localMap.find(oldVi);
                if (it != localMap.end()) {
                    newIndices.push_back(it->second);
                } else {
                    Vertex v = mesh.vertices[oldVi];
                    float lu = dot(v.pos, c.tangent) - c.minU;
                    float lv = dot(v.pos, c.bitangent) - c.minV;
                    v.uv.x = clampf(c.placedX + lu * bestScale, 0.0f, 1.0f);
                    v.uv.y = clampf(c.placedY + lv * bestScale, 0.0f, 1.0f);
                    uint32_t newVi = static_cast<uint32_t>(newVerts.size());
                    newVerts.push_back(v);
                    localMap[oldVi] = newVi;
                    newIndices.push_back(newVi);
                }
            }
        }
    }

    mesh.vertices = std::move(newVerts);
    mesh.indices = std::move(newIndices);
    mesh.hasUv = true;
}

inline void sampleBilinearRgba(
    const uint8_t* src,
    int srcW,
    int srcH,
    float u,
    float v,
    float& outR,
    float& outG,
    float& outB
) {
    float fu = clampf(u, 0.0f, 1.0f) * static_cast<float>(std::max(srcW - 1, 0));
    float fv = clampf(v, 0.0f, 1.0f) * static_cast<float>(std::max(srcH - 1, 0));
    int x0 = std::clamp(static_cast<int>(std::floor(fu)), 0, srcW - 1);
    int y0 = std::clamp(static_cast<int>(std::floor(fv)), 0, srcH - 1);
    int x1 = std::min(x0 + 1, srcW - 1);
    int y1 = std::min(y0 + 1, srcH - 1);
    float tx = fu - static_cast<float>(x0);
    float ty = fv - static_cast<float>(y0);

    const uint8_t* p00 = src + (static_cast<size_t>(y0) * srcW + x0) * 4u;
    const uint8_t* p10 = src + (static_cast<size_t>(y0) * srcW + x1) * 4u;
    const uint8_t* p01 = src + (static_cast<size_t>(y1) * srcW + x0) * 4u;
    const uint8_t* p11 = src + (static_cast<size_t>(y1) * srcW + x1) * 4u;

    const float w00 = (1.0f - tx) * (1.0f - ty) / 255.0f;
    const float w10 = tx * (1.0f - ty) / 255.0f;
    const float w01 = (1.0f - tx) * ty / 255.0f;
    const float w11 = tx * ty / 255.0f;

    outR = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
    outG = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
    outB = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
}

inline void writeScaledPixel(
    uint8_t* dst,
    float r, float g, float b,
    float scaleR, float scaleG, float scaleB,
    bool isNormalMap, float normalScale
) {
    if (isNormalMap) {
        if (std::fabs(normalScale - 1.0f) > 1e-3f) {
            float nx = (r * 2.0f - 1.0f) * normalScale;
            float ny = (g * 2.0f - 1.0f) * normalScale;
            float nz = (b * 2.0f - 1.0f);
            float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len > 1e-5f) { nx /= len; ny /= len; nz /= len; }
            else { nx = 0.0f; ny = 0.0f; nz = 1.0f; }
            r = nx * 0.5f + 0.5f;
            g = ny * 0.5f + 0.5f;
            b = nz * 0.5f + 0.5f;
        }
        dst[0] = static_cast<uint8_t>(clampf(r * 255.0f, 0.0f, 255.0f));
        dst[1] = static_cast<uint8_t>(clampf(g * 255.0f, 0.0f, 255.0f));
        dst[2] = static_cast<uint8_t>(clampf(b * 255.0f, 0.0f, 255.0f));
        dst[3] = 255u;
    } else {
        dst[0] = static_cast<uint8_t>(clampf(r * scaleR * 255.0f, 0.0f, 255.0f));
        dst[1] = static_cast<uint8_t>(clampf(g * scaleG * 255.0f, 0.0f, 255.0f));
        dst[2] = static_cast<uint8_t>(clampf(b * scaleB * 255.0f, 0.0f, 255.0f));
        dst[3] = 255u;
    }
}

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
) {
    const size_t pxCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    outRgba.assign(pxCount * 4u, 0u);
    if (!srcRgba || srcW <= 0 || srcH <= 0 || width <= 0 || height <= 0) return;

    if (!useAutoUv) {
        const bool sameSize = (srcW == width && srcH == height);
        const bool unitScale = !isNormalMap &&
                               std::fabs(scaleR - 1.0f) < 1e-4f &&
                               std::fabs(scaleG - 1.0f) < 1e-4f &&
                               std::fabs(scaleB - 1.0f) < 1e-4f;
        const bool unitNorm = isNormalMap && std::fabs(normalScale - 1.0f) <= 1e-3f;
        if (sameSize && (unitScale || unitNorm)) {
            for (size_t i = 0; i < pxCount; ++i) {
                const size_t o = i * 4u;
                outRgba[o + 0] = srcRgba[o + 0];
                outRgba[o + 1] = srcRgba[o + 1];
                outRgba[o + 2] = srcRgba[o + 2];
                outRgba[o + 3] = 255u;
            }
            return;
        }
        for (int y = 0; y < height; ++y) {
            float v = (height > 1) ? (static_cast<float>(y) / static_cast<float>(height - 1)) : 0.0f;
            for (int x = 0; x < width; ++x) {
                float u = (width > 1) ? (static_cast<float>(x) / static_cast<float>(width - 1)) : 0.0f;
                float r = 0.0f, g = 0.0f, b = 0.0f;
                if (sameSize) {
                    const size_t o = (static_cast<size_t>(y) * width + x) * 4u;
                    r = srcRgba[o + 0] / 255.0f;
                    g = srcRgba[o + 1] / 255.0f;
                    b = srcRgba[o + 2] / 255.0f;
                } else {
                    sampleBilinearRgba(srcRgba, srcW, srcH, u, v, r, g, b);
                }
                writeScaledPixel(&outRgba[(static_cast<size_t>(y) * width + x) * 4u],
                                 r, g, b, scaleR, scaleG, scaleB, isNormalMap, normalScale);
            }
        }
        return;
    }

    // Auto-UV mode: initialize to default RGB with alpha=0, then rasterize triangles via v.uv <- v.oldUv
    for (size_t i = 0; i < pxCount; ++i) {
        const size_t o = i * 4u;
        outRgba[o + 0] = defaultR;
        outRgba[o + 1] = defaultG;
        outRgba[o + 2] = defaultB;
        outRgba[o + 3] = 0u;
    }

    const size_t triCount = mesh.triangleCount();
    for (size_t ti = 0; ti < triCount; ++ti) {
        const Vertex& v0 = mesh.vertices[mesh.indices[ti * 3 + 0]];
        const Vertex& v1 = mesh.vertices[mesh.indices[ti * 3 + 1]];
        const Vertex& v2 = mesh.vertices[mesh.indices[ti * 3 + 2]];

        Vec2 p0{v0.uv.x * width, v0.uv.y * height};
        Vec2 p1{v1.uv.x * width, v1.uv.y * height};
        Vec2 p2{v2.uv.x * width, v2.uv.y * height};

        int x0 = std::clamp(static_cast<int>(std::floor(std::min({p0.x, p1.x, p2.x}))) - 1, 0, width - 1);
        int x1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.x, p1.x, p2.x}))) + 1, 0, width - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(std::min({p0.y, p1.y, p2.y}))) - 1, 0, height - 1);
        int y1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.y, p1.y, p2.y}))) + 1, 0, height - 1);

        for (int y = y0; y <= y1; ++y) {
            float py = y + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f;
                float w0, w1, w2;
                computeBarycentric2D(px, py, p0, p1, p2, w0, w1, w2);
                if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f) continue;

                w0 = std::max(w0, 0.0f);
                w1 = std::max(w1, 0.0f);
                w2 = std::max(w2, 0.0f);
                float sum = w0 + w1 + w2;
                if (sum > 1e-6f) { w0 /= sum; w1 /= sum; w2 /= sum; }

                Vec2 ouv = v0.oldUv * w0 + v1.oldUv * w1 + v2.oldUv * w2;
                float r = 0.0f, g = 0.0f, b = 0.0f;
                sampleBilinearRgba(srcRgba, srcW, srcH, ouv.x, ouv.y, r, g, b);
                writeScaledPixel(&outRgba[(static_cast<size_t>(y) * width + x) * 4u],
                                 r, g, b, scaleR, scaleG, scaleB, isNormalMap, normalScale);
            }
        }
    }
}

void bakeBaseColorToBuffer(
    const PaintMesh& mesh,
    int width,
    int height,
    const uint8_t* oldTexRgba,
    int oldTexW,
    int oldTexH,
    std::vector<uint8_t>& outBaseColorRgba
) {
    outBaseColorRgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);
    const size_t triCount = mesh.triangleCount();
    const bool useOldTex = (oldTexRgba != nullptr && oldTexW > 0 && oldTexH > 0);

    for (size_t ti = 0; ti < triCount; ++ti) {
        const Vertex& v0 = mesh.vertices[mesh.indices[ti * 3 + 0]];
        const Vertex& v1 = mesh.vertices[mesh.indices[ti * 3 + 1]];
        const Vertex& v2 = mesh.vertices[mesh.indices[ti * 3 + 2]];

        Vec2 p0{v0.uv.x * width, v0.uv.y * height};
        Vec2 p1{v1.uv.x * width, v1.uv.y * height};
        Vec2 p2{v2.uv.x * width, v2.uv.y * height};

        int x0 = std::clamp(static_cast<int>(std::floor(std::min({p0.x, p1.x, p2.x}))) - 1, 0, width - 1);
        int x1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.x, p1.x, p2.x}))) + 1, 0, width - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(std::min({p0.y, p1.y, p2.y}))) - 1, 0, height - 1);
        int y1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.y, p1.y, p2.y}))) + 1, 0, height - 1);

        for (int y = y0; y <= y1; ++y) {
            float py = y + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f;
                float w0, w1, w2;
                computeBarycentric2D(px, py, p0, p1, p2, w0, w1, w2);
                if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f) continue;

                w0 = std::max(w0, 0.0f);
                w1 = std::max(w1, 0.0f);
                w2 = std::max(w2, 0.0f);
                float sum = w0 + w1 + w2;
                if (sum > 1e-6f) { w0 /= sum; w1 /= sum; w2 /= sum; }

                float r = mesh.baseColorFactor.x;
                float g = mesh.baseColorFactor.y;
                float b = mesh.baseColorFactor.z;

                if (useOldTex) {
                    Vec2 ouv = v0.oldUv * w0 + v1.oldUv * w1 + v2.oldUv * w2;
                    float su = clampf(ouv.x, 0.0f, 1.0f);
                    float sv = clampf(ouv.y, 0.0f, 1.0f);
                    int tx = std::clamp(static_cast<int>(su * (oldTexW - 1) + 0.5f), 0, oldTexW - 1);
                    int ty = std::clamp(static_cast<int>(sv * (oldTexH - 1) + 0.5f), 0, oldTexH - 1);
                    const uint8_t* sp = oldTexRgba + (static_cast<size_t>(ty) * oldTexW + tx) * 4u;
                    r *= (sp[0] / 255.0f);
                    g *= (sp[1] / 255.0f);
                    b *= (sp[2] / 255.0f);
                } else if (mesh.hasVertexColor) {
                    r *= (v0.color.x * w0 + v1.color.x * w1 + v2.color.x * w2);
                    g *= (v0.color.y * w0 + v1.color.y * w1 + v2.color.y * w2);
                    b *= (v0.color.z * w0 + v1.color.z * w1 + v2.color.z * w2);
                }

                size_t off = (static_cast<size_t>(y) * width + x) * 4u;
                outBaseColorRgba[off + 0] = static_cast<uint8_t>(clampf(r * 255.0f, 0.0f, 255.0f));
                outBaseColorRgba[off + 1] = static_cast<uint8_t>(clampf(g * 255.0f, 0.0f, 255.0f));
                outBaseColorRgba[off + 2] = static_cast<uint8_t>(clampf(b * 255.0f, 0.0f, 255.0f));
                outBaseColorRgba[off + 3] = 255u;
            }
        }
    }
}

} // namespace kp
